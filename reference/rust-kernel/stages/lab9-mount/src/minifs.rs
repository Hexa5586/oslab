//! MiniFS 直接在借来的镜像上操作。每个文件项有 64 字节，最后 8 字节记录数据槽的起点和容量。
//! 先只做挂载和查找。检查完所有槽以后，才能把文件位置交给调用者。

use oslab_abi as abi;

/// 镜像头的字节数。只有镜像至少有这么长，才能访问各个头字段。
const HEADER: usize = abi::MINIFS_HEADER_SIZE as usize;
/// 第 0 个文件项相对于镜像起点的字节偏移。
const TABLE: usize = abi::MINIFS_ENTRY_TABLE_OFFSET as usize;
/// 文件项表的步长，每个项固定占 64 字节，空项也计入。
const ENTRY: usize = abi::MINIFS_ENTRY_SIZE as usize;
/// 名称区上限，单位为字节。长度单独保存，满 48 字节仍能表示。
const NAME: usize = abi::MINIFS_NAME_BYTES as usize;
/// 数据区起点偏移和各槽容量的对齐单位，均为 4096 字节的整数倍。
const ALIGN: usize = abi::MINIFS_DATA_ALIGNMENT as usize;

// 下列偏移都从当前文件项的第 0 字节算起。
/// 文件实际长度的起点，字段占 4 字节，以小端序记录字节数。
const FILE_LENGTH: usize = 4;
/// 名称区起点。有效长度由文件项第 1 字节给出，其余位置填零。
const FILE_NAME: usize = 8;
/// 槽起点字段的偏移。这里的 32 位数表示槽首相对于镜像首地址的字节偏移。
const SLOT_OFFSET: usize = 56;
/// 槽容量字段的偏移。这里的 32 位字节数决定该文件能增长到多大。
const SLOT_CAPACITY: usize = 60;

/// MiniFS 识别出的错误。挂载入口统一报告镜像无效，文件操作按错误种类选择错误号。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Error {
    /// 头、填充、文件项状态或槽边界不符合格式，无法安全使用整张镜像。
    Image,
    /// 两个已用文件项有完全相同的名称，无法唯一确定文件位置。
    Duplicate,
    /// 名称的长度、字符或镜像中名称区的补零不符合格式。
    Name,
}

/// 一次文件操作所用的镜像及布局。生命周期 `'a` 限定这份独占借用，镜像仍归挂载者所有。
pub struct MiniFs<'a> {
    /// 从头部到最后一个数据槽末尾的可写字节，修改会直接保留在这份镜像中。
    pub(crate) image: &'a mut [u8],
    /// 文件项总数，包含空项。合法槽号从 0 开始，小于 `count`。
    pub(crate) count: usize,
    /// 镜像头规定的普通槽容量，单位为字节。校验时核对它是否按页对齐。
    pub(crate) ordinary_capacity: usize,
}

// 镜像可能不对齐，按字节读出小端整数。
/// 从 `bytes` 的字节偏移 `at` 开始解码小端 16 位数。调用者先确认还剩两个可读字节。
fn le16(bytes: &[u8], at: usize) -> u16 {
    // 先取得恰好两个字节，再把切片转换成解码需要的定长数组。
    u16::from_le_bytes(bytes[at..at + 2].try_into().unwrap())
}

/// 从 `bytes` 中 `at` 处读取小端 32 位数，扩宽成 RV64 上可作下标的 `usize`。须有四个可读字节。
fn le32(bytes: &[u8], at: usize) -> usize {
    // 此处用偏移常量 FILE_LENGTH 的数值 4 作为宽度。切片长度确定，转换成四字节数组必定成功。
    u32::from_le_bytes(bytes[at..at + FILE_LENGTH].try_into().unwrap()) as usize
}

/// 从 `bytes` 中 `at` 处读取小端 64 位数，返回镜像中的偏移或总长度。须有八个可读字节。
fn le64(bytes: &[u8], at: usize) -> u64 {
    // FILE_NAME 的数值为 8。这里取满八个字节，不要求原地址按 u64 对齐。
    u64::from_le_bytes(bytes[at..at + FILE_NAME].try_into().unwrap())
}

/// 检查 `name` 整段字节是否可作文件名。长度为 1 到 48 字节，首字节只收 ASCII 字母或数字，
/// 后面还允许点、下划线和短横线时返回 `true`。名称中不能包含 NUL。
pub(crate) fn valid_name(name: &[u8]) -> bool {
    // 逻辑与从左到右短路。空名称不会执行 name[0] 或 name[1..]。
    !name.is_empty()
        && name.len() <= NAME
        && name[0].is_ascii_alphanumeric()
        && name[1..]
            .iter()
            .all(|byte| byte.is_ascii_alphanumeric() || matches!(byte, b'.' | b'_' | b'-'))
}

/// 把从零开始的槽号 `index` 换算为镜像内的文件项字节偏移。调用者先确认整张表有效且槽号在表内。
fn entry_at(index: usize) -> usize {
    // 第 0 项紧跟在镜像头后面。返回相对镜像起点的字节偏移，后面再用它截取切片。
    TABLE + index * ENTRY
}

/// 从 `image` 的第 `index` 个文件项借出有效名称，跳过末尾补零。只传入已检查长度的已用项。
fn used_name(image: &[u8], index: usize) -> &[u8] {
    let at = entry_at(index);
    // 第 1 字节给出名称长度。名称恰好填满整个字段时，末尾也没有额外的 NUL。
    &image[at + FILE_NAME..at + FILE_NAME + image[at + 1] as usize]
}

impl<'a> MiniFs<'a> {
    /// 按镜像头、项表、数据槽的顺序检查 `image`，全程不改动内容。
    /// 成功返回独占这段内存的 `MiniFs`，由挂载入口决定何时替换原来的根。
    /// 布局错误返回 `Image`，非法名称或重名分别返回 `Name`、`Duplicate`。
    pub fn init(image: &'a mut [u8]) -> Result<Self, Error> {
        // 先确认固定头完整，后面才可以直接取出各个小端字段和末尾的保留区。
        if image.len() < HEADER {
            return Err(Error::Image);
        }
        if image[..8] != abi::MINIFS_MAGIC
            || u32::from(le16(image, 8)) != abi::MINIFS_VERSION
            || le16(image, 10) as usize != HEADER
            || le16(image, 12) as usize != ENTRY
            || le16(image, 14) as usize != NAME
            || le64(image, 24) != TABLE as u64
            || image[48..64].iter().any(|byte| *byte != 0)
        {
            return Err(Error::Image);
        }
        // 总项数和普通槽容量来自镜像头，不能用课程镜像的固定项数推断这张表的大小。
        let count = le32(image, 16);
        let ordinary_capacity = le32(image, 20);
        if count == 0 || ordinary_capacity < ALIGN || ordinary_capacity % ALIGN != 0 {
            return Err(Error::Image);
        }

        // 先算表的末尾，再向上对齐。表后、数据区前的填充也属于这份镜像。
        let table_end = count
            .checked_mul(ENTRY)
            .and_then(|bytes| TABLE.checked_add(bytes))
            .ok_or(Error::Image)?;
        let data = table_end.checked_add(ALIGN - 1).ok_or(Error::Image)? / ALIGN * ALIGN;
        // 以实际切片长度为边界独立算出数据区位置，再与头部声明比对。核对完才能读取填充。
        if data > image.len()
            || le64(image, 32) != data as u64
            || le64(image, 40) != image.len() as u64
        {
            return Err(Error::Image);
        }
        if image[table_end..data].iter().any(|byte| *byte != 0) {
            return Err(Error::Image);
        }

        // next 是下一槽应该开始的位置。每走一项都向前推进该项自己的容量。
        let mut next = data;
        for index in 0..count {
            let at = entry_at(index);
            let entry = &image[at..at + ENTRY];
            let start = le32(entry, SLOT_OFFSET);
            let capacity = le32(entry, SLOT_CAPACITY);
            // 起点必须紧接前一槽，不能留下空洞或与之重叠。用 checked_add 防止末地址回绕。
            if start != next || capacity < ALIGN || capacity % ALIGN != 0 {
                return Err(Error::Image);
            }
            next = start.checked_add(capacity).ok_or(Error::Image)?;
            if next > image.len() {
                return Err(Error::Image);
            }
            // 空闲项仍有固定的数据槽。只要求前 56 字节归零，最后 8 字节继续标明槽的位置和容量。
            if entry[0] == abi::MINIFS_ENTRY_STATE_FREE as u8 {
                if entry[..SLOT_OFFSET].iter().any(|byte| *byte != 0) {
                    return Err(Error::Image);
                }
                continue;
            }
            // 后续查找会直接按文件长度截取数据，这里先保证它不会越过本槽末尾。
            if entry[0] != abi::MINIFS_ENTRY_STATE_USED as u8
                || entry[2..4].iter().any(|byte| *byte != 0)
                || le32(entry, FILE_LENGTH) > capacity
            {
                return Err(Error::Image);
            }
            // 先验证长度再创建切片。比较文件名时只看有效字节，名称区其余位置必须为零。
            let length = entry[1] as usize;
            if length == 0
                || length > NAME
                || !valid_name(&entry[FILE_NAME..FILE_NAME + length])
                || entry[FILE_NAME + length..SLOT_OFFSET]
                    .iter()
                    .any(|byte| *byte != 0)
            {
                return Err(Error::Name);
            }
            // 前面各项的名称长度都已查过，逐项比较就能发现重名。
            for prior in 0..index {
                if image[entry_at(prior)] == abi::MINIFS_ENTRY_STATE_USED as u8
                    && used_name(image, prior) == &entry[FILE_NAME..FILE_NAME + length]
                {
                    return Err(Error::Duplicate);
                }
            }
        }

        // 每个槽都在镜像内还不够。最后一个槽后面也不能多出字节。
        if next != image.len() {
            return Err(Error::Image);
        }
        Ok(Self {
            image,
            count,
            ordinary_capacity,
        })
    }

    /// 在当前根中查找 `name`。非法名称返回 `Err(Error::Name)`，合法但不存在返回 `Ok(None)`，
    /// 找到则返回 `Ok(Some(index))`，其中 `index` 是槽号，空槽也占编号。
    fn find(&self, name: &[u8]) -> Result<Option<usize>, Error> {
        if !valid_name(name) {
            return Err(Error::Name);
        }
        // 只比较已用项。切片相等要求长度和内容全部相同，cat 不会匹配 cat-notes。
        Ok((0..self.count).find(|&index| {
            self.image[entry_at(index)] == abi::MINIFS_ENTRY_STATE_USED as u8
                && used_name(self.image, index) == name
        }))
    }

    /// 按 `name` 借用镜像内的文件内容，返回切片的有效期受当前借用限制。
    /// 名称非法返回 `Err(Error::Name)`，查无此项返回 `Ok(None)`，空文件则返回包含空切片的 `Ok(Some(...))`。
    pub fn lookup(&self, name: &[u8]) -> Result<Option<&[u8]>, Error> {
        let Some(index) = self.find(name)? else {
            return Ok(None);
        };
        let at = entry_at(index);
        // 用实际文件长度截取。即使底层槽中还存有文件缩短前的旧字节，调用者也看不到它们。
        let start = le32(self.image, at + SLOT_OFFSET);
        let length = le32(self.image, at + FILE_LENGTH);
        Ok(Some(&self.image[start..start + length]))
    }
}
