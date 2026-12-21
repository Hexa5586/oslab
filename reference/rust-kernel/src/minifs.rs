//! MiniFS 直接在借来的镜像上操作。每个文件项有 64 字节，最后 8 字节记录数据槽的起点和容量。
//! 删除文件时要留下这两个数，下一次创建还得靠它们找到空位。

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

/// 选做接口共用的 56 字节记录。按小端序逐字段填入，再按字节写给用户，允许目的地址未对齐。
pub(crate) type FileInfoBytes = [u8; size_of::<abi::oslab_file_info>()];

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
    /// 挂载遇到重名文件，或创建、改名时目标名已被其他文件占用。
    Duplicate,
    /// 名称的长度、字符或镜像中名称区的补零不符合格式。
    Name,
    /// 没有容量符合要求的空闲普通槽，无法新建文件。
    NoSpace,
    /// 名称合法，但当前根中没有对应的已用文件项。
    NotFound,
    /// 新文件内容超过这个文件自己的槽容量，不能继续写入。
    TooLarge,
}

/// 一次文件操作所用的镜像及布局。生命周期 `'a` 限定这份独占借用，镜像仍归挂载者所有。
pub struct MiniFs<'a> {
    /// 从头部到最后一个数据槽末尾的可写字节，修改会直接保留在这份镜像中。
    pub(crate) image: &'a mut [u8],
    /// 文件项总数，包含空项。合法槽号从 0 开始，小于 `count`。
    pub(crate) count: usize,
    /// 镜像头规定的普通槽容量，单位为字节。新建文件时按此值挑选空槽。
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

    /// 按已用槽号 `index` 生成文件信息副本。前两个小端 32 位数分别是名称字节数和文件字节数，
    /// 接着存放名称。用户只看到这条记录，无法从中得知槽首地址。
    fn info(&self, index: usize) -> FileInfoBytes {
        let name = used_name(self.image, index);
        let at = entry_at(index);
        // 整条记录以零填充。文件长度在镜像里已经是小端格式，可以原样复制。
        let mut result = [0; size_of::<abi::oslab_file_info>()];
        result[..4].copy_from_slice(&(name.len() as u32).to_le_bytes());
        result[4..8].copy_from_slice(&self.image[at + FILE_LENGTH..at + FILE_NAME]);
        result[8..8 + name.len()].copy_from_slice(name);
        result
    }

    /// 从 `cursor` 指定的槽开始，返回下一次应传的槽号和本次找到的文件信息。
    /// 跳过空槽，直到表尾都没有文件时返回 `None`。大于项数的游标由系统调用层拒绝。
    pub fn next_file(&self, cursor: usize) -> Option<(usize, FileInfoBytes)> {
        // 以零为初始游标。每次返回命中位置加一，连续调用就不会一直读到同一项。
        let index = (cursor..self.count)
            .find(|&i| self.image[entry_at(i)] == abi::MINIFS_ENTRY_STATE_USED as u8)?;
        Some((index + 1, self.info(index)))
    }

    /// 按 `name` 取得文件信息副本，空文件也有一条完整记录。非法名称返回 `Name`，无此文件返回 `NotFound`。
    pub fn stat(&self, name: &[u8]) -> Result<FileInfoBytes, Error> {
        // 先把“查无此名”转换成错误，保证 info 只会接收已用项的槽号。
        let index = self.find(name)?.ok_or(Error::NotFound)?;
        Ok(self.info(index))
    }

    /// 将已校验的 `name` 写入有效槽号 `index` 对应的名称区。只更新名称及名称长度，保留文件内容和槽位置。
    fn set_name(&mut self, index: usize, name: &[u8]) {
        let at = entry_at(index);
        self.image[at + 1] = name.len() as u8;
        self.image[at + FILE_NAME..at + FILE_NAME + name.len()].copy_from_slice(name);
        // 短名替换长名时抹掉旧后缀，否则下次挂载会发现名称区有非零填充。
        self.image[at + FILE_NAME + name.len()..at + SLOT_OFFSET].fill(0);
    }

    /// 将 `old` 改为 `new`。同一个文件改回原名也成功，成功返回 `Ok(())`。
    /// 非法名称、原文件不存在或目标名被占用分别返回 `Name`、`NotFound`、`Duplicate`，原项保持不变。
    pub fn rename(&mut self, old: &[u8], new: &[u8]) -> Result<(), Error> {
        // 先核对两个名称再判断源文件是否存在，避免把错误的新名称掩盖成“源文件不存在”。
        let source = self.find(old)?;
        let target = self.find(new)?;
        let index = source.ok_or(Error::NotFound)?;
        // 目标就是源文件时无需改写，只有占用另一个槽的同名文件才算冲突。
        if target == Some(index) {
            return Ok(());
        }
        if target.is_some() {
            return Err(Error::Duplicate);
        }
        self.set_name(index, new);
        Ok(())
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

    /// 按 `name` 查询该文件自己的槽容量，返回可写的最大字节数。名称非法或无此文件分别返回 `Name`、`NotFound`。
    pub fn capacity(&self, name: &[u8]) -> Result<usize, Error> {
        // 大文件可能占用比普通槽更大的空间，要读这个项里的容量字段。
        let index = self.find(name)?.ok_or(Error::NotFound)?;
        Ok(le32(self.image, entry_at(index) + SLOT_CAPACITY))
    }

    /// 按 `name` 新建空文件，成功返回 `Ok(())`。非法名称、文件已存在、没有普通空槽分别返回
    /// `Name`、`Duplicate`、`NoSpace`。失败时不占用文件项。
    pub fn create(&mut self, name: &[u8]) -> Result<(), Error> {
        if self.find(name)?.is_some() {
            return Err(Error::Duplicate);
        }
        // 从低槽号向后找，须同时满足空闲和容量相等。空出来的大文件槽也要跳过。
        let index = (0..self.count)
            .find(|&index| {
                let at = entry_at(index);
                self.image[at] == abi::MINIFS_ENTRY_STATE_FREE as u8
                    && le32(self.image, at + SLOT_CAPACITY) == self.ordinary_capacity
            })
            .ok_or(Error::NoSpace)?;
        // 空项的长度在挂载或删除时已保证为零，标记占用并写好名称即可。
        let at = entry_at(index);
        self.image[at] = abi::MINIFS_ENTRY_STATE_USED as u8;
        self.set_name(index, name);
        Ok(())
    }

    /// 按 `name` 删除一个文件，成功返回 `Ok(())`。名称非法或文件不存在分别返回 `Name`、`NotFound`，镜像不变。
    pub fn delete(&mut self, name: &[u8]) -> Result<(), Error> {
        let index = self.find(name)?.ok_or(Error::NotFound)?;
        let at = entry_at(index);
        // 只清除状态、名称和长度，保留最后 8 字节的槽布局。数据区未擦除，复用时新文件的初始长度仍为零。
        self.image[at..at + SLOT_OFFSET].fill(0);
        Ok(())
    }

    /// 用 `length` 字节整体覆盖 `name` 对应的文件。调用者先验证全部源页，提供能一次写满目标切片的 `copy`。
    /// 名称非法、无此文件、长度超出该槽容量时分别返回 `Name`、`NotFound`、`TooLarge`，不会调用 `copy`。
    /// 复制完毕并更新长度后返回 `Ok(())`。传入 0 可以将文件截为空文件。
    pub(crate) fn write_validated(
        &mut self,
        name: &[u8],
        length: usize,
        copy: impl FnOnce(&mut [u8]),
    ) -> Result<(), Error> {
        let index = self.find(name)?.ok_or(Error::NotFound)?;
        let at = entry_at(index);
        if length > le32(self.image, at + SLOT_CAPACITY) {
            return Err(Error::TooLarge);
        }
        let start = le32(self.image, at + SLOT_OFFSET);
        // 只借出本次要填满的范围。回调没有报告部分失败的途径，所以验证必须在开始写入前完成。
        copy(&mut self.image[start..start + length]);
        // 容量字段本身是 32 位，前面的上限检查保证 length 转成 u32 不丢信息。
        self.image[at + FILE_LENGTH..at + FILE_NAME]
            .copy_from_slice(&(length as u32).to_le_bytes());
        Ok(())
    }
}
