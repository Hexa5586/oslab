//! 由内核挂载和查找。下一步才会接收用户态传来的文件名。

use crate::minifs::MiniFs;
use crate::runtime::KernelCell;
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
