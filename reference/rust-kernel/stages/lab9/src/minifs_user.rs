//! 挂载和卸载由 S 态发起。用户程序按名字操作文件，也可以逐项查询当前目录。
//! 这一层检查用户地址，再把内核里的字节交给 MiniFs。

use crate::runtime::KernelCell;
use crate::minifs::{Error as FsError, FileInfoBytes, MiniFs};
use crate::sv39::Space;
use crate::user_copy::{self, Direction};
use oslab_abi as abi;

/// 用户和内核接口共用的文件名上限，按字节计。合法名称不含终止符。
const NAME_MAX: usize = abi::MINIFS_NAME_BYTES as usize;

/// 内核保留的挂载信息。镜像内存由挂载者提供，只在每次访问时临时借出可写切片。
struct MountedImage {
    /// 镜像在内核中的首地址，卸载或成功换根后不再通过这个地址访问旧镜像。
    address: usize,
    /// 经过挂载检查的完整镜像字节数，包含头部、表、对齐填充和所有数据槽。
    bytes: usize,
    /// 已经核对过表边界的文件项总数，包含空项。
    count: usize,
    /// 镜像头规定的普通槽容量，单位为字节，个别槽可以有不同的容量。
    ordinary_capacity: usize,
}

/// 全内核共享的当前根。开机或卸载后为 `None`，挂载成功才写入新的布局。
static ROOT: KernelCell<Option<MountedImage>> = KernelCell::new(None);

/// 在一次操作里独占当前根。将临时的 `MiniFs` 交给 `action`，原样返回其结果。
/// 未挂载时返回 `Err(ENOENT)`，不会调用 `action`。闭包结束前不能再次借根或切换任务，
/// 返回值 `T` 不能借用本次操作创建的切片。
pub(crate) fn with_root<T>(
    action: impl FnOnce(&mut MiniFs<'_>) -> Result<T, i64>,
) -> Result<T, i64> {
    ROOT.with(|root| {
        let mounted = root.as_ref().ok_or(abi::ENOENT)?;
        // 挂载约定保证内存仍然有效。只在本轮操作中借出切片，闭包结束就归还。
        let image =
            unsafe { core::slice::from_raw_parts_mut(mounted.address as *mut u8, mounted.bytes) };
        // 沿用挂载时的检查结果。整个调用期间持有 ROOT，别的操作不能同时替换这份布局。
        let mut fs = MiniFs {
            image,
            count: mounted.count,
            ordinary_capacity: mounted.ordinary_capacity,
        };
        action(&mut fs)
    })
}

/// 把 `image` 起始的 `image_bytes` 个字节挂为可写根。成功返回 0，原根随之失效。
/// 空指针、长度或地址越界、镜像格式错误均返回 `-EINVAL` 并保留原来的根。
///
/// # Safety
/// 非空的 `image` 须指向同一分配内连续、已初始化、可读写的 `image_bytes` 字节，挂载期间保持有效。
/// 换根前须等文件操作结束。挂载后，在内核独占镜像时，其他代码不得同时访问这段内存。
#[unsafe(no_mangle)]
pub unsafe extern "C" fn oslab_minifs_mount(image: *mut u8, image_bytes: u64) -> i32 {
    // 切片长度不能超过 isize 的正数范围，且起点加长度不能回绕。实际内存的有效性由挂载者保证。
    if image.is_null()
        || image_bytes > isize::MAX as u64
        || image.addr().checked_add(image_bytes as usize).is_none()
    {
        return -abi::EINVAL as i32;
    }
    // 按上面的范围和挂载者的承诺构造临时切片，先让 MiniFs 校验所有项，失败时还没碰 ROOT。
    let bytes = unsafe { core::slice::from_raw_parts_mut(image, image_bytes as usize) };
    let Ok(fs) = MiniFs::init(bytes) else {
        return -abi::EINVAL as i32;
    };

    // 前面的检查都只看新镜像。到这里才准备好替换原来的根。
    let mounted = MountedImage {
        address: image as usize,
        bytes: image_bytes as usize,
        count: fs.count,
        ordinary_capacity: fs.ordinary_capacity,
    };
    ROOT.with(|root| *root = Some(mounted));
    0
}

/// 解除内核对当前镜像的借用。镜像归挂载者，内核不释放内存。始终返回 0，重复卸载也成功。
#[unsafe(no_mangle)]
pub extern "C" fn oslab_minifs_unmount() -> i32 {
    // 只丢弃地址和布局。先前借出的文件指针随本次卸载失效。
    ROOT.with(|root| *root = None);
    0
}

/// 按 `name` 指向的 `name_bytes` 个字节查找文件。成功返回 0，将只读起点写入 `out_file`，实际字节数写入 `out_bytes`。
/// 参数非法返回 `-EINVAL`，未挂载或无此文件返回 `-ENOENT`。任一输出指针为空时两个位置都不写，
/// 否则失败时分别写入空指针和 0。空文件查找成功，其长度同样为 0。
///
/// # Safety
/// 非空的 `name` 在合法长度下须指向连续可读的名称字节。两个非空输出位置须对齐且可写。
/// 名称和输出位置须彼此独立，并与内核独占的镜像分离。返回的指针只可在文件未被修改、
/// 根未被替换或卸载时按返回长度读取，且不能与内核对镜像的独占访问重叠。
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
    // 两个输出位置均已过非空检查，可按调用约定写入。先清空，后面的失败分支就不会留下旧结果。
    unsafe {
        out_file.write(core::ptr::null());
        out_bytes.write(0);
    }
    if name_bytes == 0 || name_bytes > NAME_MAX as u64 || name.is_null() {
        return -abi::EINVAL as i32;
    }
    // 长度已限制到名称区可容纳的范围，调用方保证这段内核内存连续可读。
    let name = unsafe { core::slice::from_raw_parts(name, name_bytes as usize) };
    // 有无挂载只影响能不能找到文件，不能把非法名称误报成文件不存在。
    if !crate::minifs::valid_name(name) {
        return -abi::EINVAL as i32;
    }
    with_root(|fs| {
        let file = fs
            .lookup(name)
            .map_err(|_| abi::EINVAL)?
            .ok_or(abi::ENOENT)?;
        // 这里只把地址和长度复制给调用者。切片借用随闭包结束，底层内存仍由挂载者保管。
        unsafe {
            out_file.write(file.as_ptr());
            out_bytes.write(file.len() as u64);
        }
        Ok(())
    })
    .map_or_else(|e| -e as i32, |_| 0)
}

/// 把文件操作的 `error` 映射到 ABI 的正错误号，留到写入用户寄存器时再取负。
fn fs_error(error: FsError) -> i64 {
    match error {
        // 目录项重名与普通槽用完需要调用者采取不同的处理方式，因此分别报告 EEXIST 和 ENOSPC。
        FsError::Name => abi::EINVAL,
        FsError::NotFound => abi::ENOENT,
        FsError::TooLarge => abi::EFBIG,
        FsError::Duplicate => abi::EEXIST,
        FsError::NoSpace => abi::ENOSPC,
        _ => abi::EINVAL,
    }
}

/// 从 `space` 中 `pointer` 所指的用户地址复制 `length` 字节，返回内核数组和其中的有效长度。
/// 空名返回 `EINVAL`，超过 48 字节返回 `ENAMETOOLONG`，地址错误沿用用户复制的错误号。
/// 这里只检查长度和可读性，名称字符由文件系统检查。
fn copy_name(
    space: &Space,
    pointer: usize,
    length: u64,
) -> Result<([u8; NAME_MAX], usize), i64> {
    if length == 0 {
        return Err(abi::EINVAL);
    }
    if length > NAME_MAX as u64 {
        return Err(abi::ENAMETOOLONG);
    }
    // 先在原始整数宽度下核对上限，再把长度用作固定数组的切片终点。
    let length = length as usize;
    let mut name = [0; NAME_MAX];
    user_copy::copy_in(space, pointer, &mut name[..length]).map_err(user_copy::Error::errno)?;
    Ok((name, length))
}

/// 将 `info` 的 56 个字节写入 `space` 中从 `out` 开始的用户缓冲区。
/// 整段可写才复制并返回 `Ok(())`，地址回绕或页不可写返回正错误号，跨页记录也不会只写一半。
fn copy_info(space: &Space, out: usize, info: &FileInfoBytes) -> Result<(), i64> {
    // 这里返回 EOVERFLOW 或 EFAULT，系统调用出口写入 a0 时才分别变成 -75 或 -14。
    user_copy::copy_out(space, out, info).map_err(user_copy::Error::errno)
}

/// 按文件系统调用号 `number` 解释 `arguments` 中保存的 a0 到 a3。枚举使用起始槽号和输出地址，
/// 其余调用先传文件名地址和字节数，后两个参数用于结果地址、读写缓冲区或新名称。
/// 读成功返回实际字节数，枚举返回下次的槽号或 0，其余成功返回 0。失败返回正错误号，
/// 包括没有当前任务的 `EFAULT` 和没有挂载镜像的 `ENOENT`。
pub fn dispatch(number: usize, arguments: [usize; 4]) -> Result<usize, i64> {
    if crate::task::current_id().is_none() {
        return Err(abi::EFAULT);
    }
    // 先借根再借任务地址空间，在一次不切换任务的操作中完成查表和跨页复制。
    with_root(|fs| {
        crate::task::with_current_space(|space| {
            if number == abi::SYS_FILE_NEXT {
                let [cursor, out, _, _] = arguments;
                // 等于项数是合法的末尾游标，只有越过表尾才算错误。
                if cursor > fs.count {
                    return Err(abi::EINVAL);
                }
                let Some((next, info)) = fs.next_file(cursor) else {
                    // 到末尾时不需要访问 out，哪怕它是空指针。
                    return Ok(0);
                };
                copy_info(space, out, &info)?;
                return Ok(next);
            }

            // 后面用切片长度比较名称，去掉内核暂存数组里与名称无关的尾部填充。
            let (name, length) = copy_name(space, arguments[0], arguments[1] as u64)?;
            let name = &name[..length];
            let pointer = arguments[2];
            let extent = arguments[3];
            match number {
                abi::SYS_FILE_STAT => {
                    // 先查到文件再写出元数据。文件不存在时不访问用户的输出区。
                    let info = fs.stat(name).map_err(fs_error)?;
                    copy_info(space, pointer, &info)?;
                    Ok(0)
                }
                abi::SYS_FILE_RENAME => {
                    // 旧名非法时就返回，不读取第二段用户内存。
                    if !crate::minifs::valid_name(name) {
                        return Err(abi::EINVAL);
                    }
                    let (new_name, n) = copy_name(space, pointer, extent as u64)?;
                    fs.rename(name, &new_name[..n]).map_err(fs_error)?;
                    Ok(0)
                }
                abi::SYS_FILE_CREATE => {
                    // 新文件从空内容开始，名称之外无需再从用户空间读取数据。
                    fs.create(name).map_err(fs_error)?;
                    Ok(0)
                }
                abi::SYS_FILE_DELETE => {
                    // 删除只使文件项重新空闲，镜像中其余文件和槽号都保持原位。
                    fs.delete(name).map_err(fs_error)?;
                    Ok(0)
                }
                abi::SYS_FILE_READ => {
                    let contents = fs.lookup(name).map_err(fs_error)?.ok_or(abi::ENOENT)?;
                    // 整份放不下时，一个字节也不写。
                    if extent < contents.len() {
                        return Err(abi::EMSGSIZE);
                    }
                    // 只检查并写入文件实际占用的字节。文件为空时不访问用户地址。
                    user_copy::copy_out(space, pointer, contents)
                        .map_err(user_copy::Error::errno)?;
                    Ok(contents.len())
                }
                abi::SYS_FILE_WRITE => {
                    // 写入以 extent 为新长度，受目标槽容量限制。传入 0 就能把文件截为空文件。
                    if extent > fs.capacity(name).map_err(fs_error)? {
                        return Err(abi::EFBIG);
                    }
                    // 先检查所有源页。文件操作期间不抢占，所以复制到第二页时，原先的映射仍然有效。
                    user_copy::validate(space, pointer, extent, Direction::ReadFromUser)
                        .map_err(user_copy::Error::errno)?;
                    // 回调直接把数据写入槽，避免另分配与文件等大的临时缓冲区。整个回调成功后才改长度。
                    fs.write_validated(name, extent, |output| {
                        user_copy::copy_in(space, pointer, output)
                            .expect("写文件时源页面的映射发生了变化");
                    })
                    .map_err(fs_error)?;
                    Ok(0)
                }
                _ => unreachable!(),
            }
        })
    })
}
