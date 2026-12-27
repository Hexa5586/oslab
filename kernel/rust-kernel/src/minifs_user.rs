// 挂载与从内核侧按名字查找文件。
// 用户程序发起的文件调用会在后续步骤加入这个模块。

use crate::abi;
use crate::minifs::{Error as FsError, FileInfoBytes, MiniFs};
use crate::runtime::KernelCell;
use crate::task;

// 文件名最多占 48 字节。
const NAME_MAX: usize = abi::MINIFS_NAME_BYTES as usize;

// 内核记住当前镜像的位置和布局。
struct MountedImage {
    // 镜像首地址。卸载或成功换根后不再通过这个地址访问旧镜像。
    address: usize,
    // 经过检查的完整镜像长度。
    bytes: usize,
    // 文件项总数，包含空闲项。
    count: usize,
    // 镜像头规定的普通槽容量。
    ordinary_capacity: usize,
}

// 全内核共享的当前根。没有挂载时为 None。
static ROOT: KernelCell<Option<MountedImage>> = KernelCell::new(None);

// 在一次操作中独占当前根，把临时构造的 MiniFs 交给 action。
// 未挂载时返回 Err(ENOENT)，不会执行 action。
pub(crate) fn with_root<T>(
    action: impl FnOnce(&mut MiniFs<'_>) -> Result<T, i64>,
) -> Result<T, i64> {
    ROOT.with(|root| {
        let mounted = root.as_ref().ok_or(abi::ENOENT)?;
        // 挂载约定保证这段内存在挂载期间一直有效。
        let image = unsafe {
            core::slice::from_raw_parts_mut(
                mounted.address as *mut u8,
                mounted.bytes,
            )
        };
        let mut fs = MiniFs {
            image,
            count: mounted.count,
            ordinary_capacity: mounted.ordinary_capacity,
        };
        action(&mut fs)
    })
}

// 把 image 起始的 image_bytes 个字节挂为当前根。
// 成功返回 0，参数或镜像格式错误返回 -22，并保留原来的根。
// 安全要求：image 必须指向一段连续、可读写、在挂载期间保持有效的内存。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_minifs_mount(
    image: *mut u8,
    image_bytes: u64,
) -> i32 {
    if image.is_null()
        || image_bytes > isize::MAX as u64
        || (image as usize)
            .checked_add(image_bytes as usize)
            .is_none()
    {
        return -abi::EINVAL as i32;
    }

    // 先检查新镜像。失败时还没有修改 ROOT，所以旧根仍然可用。
    let bytes = unsafe {
        core::slice::from_raw_parts_mut(image, image_bytes as usize)
    };
    let Ok(fs) = MiniFs::init(bytes) else {
        return -abi::EINVAL as i32;
    };

    let mounted = MountedImage {
        address: image as usize,
        bytes: image_bytes as usize,
        count: fs.count,
        ordinary_capacity: fs.ordinary_capacity,
    };
    ROOT.with(|root| *root = Some(mounted));
    0
}

// 解除当前挂载。只清除内核记录的根，不释放调用者提供的镜像内存。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_minifs_unmount() -> i32 {
    ROOT.with(|root| *root = None);
    0
}

// 按 name 指向的 name_bytes 个字节查找文件。
// 成功返回 0，并写出只读内容首地址和文件实际长度。
// 参数错误返回 -22，未挂载或找不到文件返回 -2。
// 两个输出指针都有效时，失败会把它们分别写成空指针和 0。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_minifs_lookup(
    name: *const u8,
    name_bytes: u64,
    out_file: *mut *const u8,
    out_bytes: *mut u64,
) -> i32 {
    if out_file.is_null() || out_bytes.is_null() {
        return -abi::EINVAL as i32;
    }

    // 先清空输出，后续失败分支不会留下旧结果。
    unsafe {
        out_file.write(core::ptr::null());
        out_bytes.write(0);
    }

    if name.is_null()
        || name_bytes == 0
        || name_bytes > NAME_MAX as u64
    {
        return -abi::EINVAL as i32;
    }

    let name = unsafe {
        core::slice::from_raw_parts(name, name_bytes as usize)
    };

    // 先检查名字本身是否合法，再判断有没有挂载和文件是否存在。
    if !crate::minifs::valid_name(name) {
        return -abi::EINVAL as i32;
    }

    with_root(|fs| {
        let file = fs
            .lookup(name)
            .map_err(|_| abi::EINVAL)?
            .ok_or(abi::ENOENT)?;
        unsafe {
            out_file.write(file.as_ptr());
            out_bytes.write(file.len() as u64);
        }
        Ok(())
    })
    .map_or_else(|error| -error as i32, |_| 0)
}

// 把文件系统错误转换成 ABI 的正错误号。
// 系统调用出口会把这个正数取负后写入 a0。
fn fs_error(error: FsError) -> i64 {
    match error {
        FsError::Name => abi::EINVAL,
        FsError::NotFound => abi::ENOENT,
        FsError::TooLarge => abi::EFBIG,
        FsError::Duplicate => abi::EEXIST,
        FsError::NoSpace => abi::ENOSPC,
        _ => abi::EINVAL,
    }
}

// 从当前任务的用户内存复制文件名。
// 长度为 0 返回 EINVAL，超过 48 字节返回 ENAMETOOLONG。
// 地址加法溢出返回 EOVERFLOW，不可读返回 EFAULT。
// 这里只检查长度和可读性，名称字符由 MiniFS 继续检查。
fn copy_name(
    space: *mut core::ffi::c_void,
    pointer: usize,
    length: u64,
) -> Result<([u8; NAME_MAX], usize), i64> {
    if length == 0 {
        return Err(abi::EINVAL);
    }
    if length > NAME_MAX as u64 {
        return Err(abi::ENAMETOOLONG);
    }

    let length = length as usize;
    let mut name = [0u8; NAME_MAX];
    task::copy_from_user(space, pointer, &mut name[..length])?;
    Ok((name, length))
}

// 把 56 字节文件信息记录复制到用户内存。
// 整段可写才复制，失败时保持用户输出区原样。
fn copy_info(
    space: *mut core::ffi::c_void,
    out: usize,
    info: &FileInfoBytes,
) -> Result<(), i64> {
    task::copy_to_user(space, out, info)
}

// 处理用户程序发起的四个文件系统调用。
// a0 到 a3 的含义依次为：文件名地址、文件名长度、数据地址或目标地址、长度或容量。
// 成功返回写出的字节数或 0，失败返回正错误号。
pub fn dispatch(
    number: usize,
    arguments: [usize; 4],
) -> Result<usize, i64> {
    let Some(id) = task::current_id() else {
        return Err(abi::EFAULT);
    };
    let Some(space) = task::address_space(id) else {
        return Err(abi::EFAULT);
    };

    // 先确认当前根存在，再按调用号处理参数。
    with_root(|fs| {
        // file_next 的参数是游标和输出地址，没有文件名。
        if number == abi::SYS_FILE_NEXT {
            let cursor = arguments[0];
            let out = arguments[1];

            // 游标等于文件项总数是合法的结束位置，大于总数才是参数错误。
            if cursor > fs.count {
                return Err(abi::EINVAL);
            }

            let Some((next, info)) = fs.next_file(cursor) else {
                // 到目录末尾时直接返回 0，不检查输出地址。
                return Ok(0);
            };

            copy_info(space, out, &info)?;
            return Ok(next);
        }

        let (name, length) = copy_name(
            space,
            arguments[0],
            arguments[1] as u64,
        )?;
        let name = &name[..length];
        let pointer = arguments[2];
        let extent = arguments[3];

        match number {
            abi::SYS_FILE_STAT => {
                // 先查找文件，成功后才写用户输出区。
                // 文件不存在时即使输出地址无效，也返回 -2。
                let info = fs.stat(name).map_err(fs_error)?;
                copy_info(space, pointer, &info)?;
                Ok(0)
            }

            abi::SYS_FILE_RENAME => {
                // 旧名字不合法时先返回，不再读取用户给出的新名字地址。
                if !crate::minifs::valid_name(name) {
                    return Err(abi::EINVAL);
                }

                // a2 和 a3 分别放新名字地址和新名字长度。
                let (new_name, new_length) = copy_name(
                    space,
                    pointer,
                    extent as u64,
                )?;
                fs.rename(name, &new_name[..new_length])
                    .map_err(fs_error)?;
                Ok(0)
            }
            
            abi::SYS_FILE_CREATE => {
                fs.create(name).map_err(fs_error)?;
                Ok(0)
            }

            abi::SYS_FILE_DELETE => {
                fs.delete(name).map_err(fs_error)?;
                Ok(0)
            }

            abi::SYS_FILE_READ => {
                let contents = fs
                    .lookup(name)
                    .map_err(fs_error)?
                    .ok_or(abi::ENOENT)?;

                // 整份文件放不下时，一个字节也不写。
                if extent < contents.len() {
                    return Err(abi::EMSGSIZE);
                }

                // 只检查并写入文件实际占用的字节。空文件不访问目标地址。
                task::copy_to_user(space, pointer, contents)?;
                Ok(contents.len())
            }

            abi::SYS_FILE_WRITE => {
                // 先比较新长度和该文件自己的槽容量。
                // 超过容量时立即返回，连源地址都不检查。
                if extent > fs.capacity(name).map_err(fs_error)? {
                    return Err(abi::EFBIG);
                }

                // 先检查完整源区间，保证不会复制到一半才发现越界。
                task::validate_user_read(space, pointer, extent)?;

                // 把用户数据直接复制进数据槽，全部复制完成后再更新文件长度。
                fs.write_validated(name, extent, |output| {
                    task::copy_from_user(space, pointer, output)
                        .expect("写文件时源页面映射发生了变化");
                })
                .map_err(fs_error)?;
                Ok(0)
            }

            _ => Err(abi::ENOSYS),
        }
    })
}

