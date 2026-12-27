// MiniFS 在借来的内存盘镜像上工作。每个文件项固定占 64 字节，
// 最后 8 字节记录数据槽起点和容量。

use crate::abi;

// 镜像头、文件项表和名称区的固定大小，单位均为字节。
const HEADER: usize = abi::MINIFS_HEADER_SIZE as usize;
const TABLE: usize = abi::MINIFS_ENTRY_TABLE_OFFSET as usize;
const ENTRY: usize = abi::MINIFS_ENTRY_SIZE as usize;
const NAME: usize = abi::MINIFS_NAME_BYTES as usize;
const ALIGN: usize = abi::MINIFS_DATA_ALIGNMENT as usize;

// 文件项内各字段相对本项开头的偏移。
const FILE_LENGTH: usize = 4;
const FILE_NAME: usize = 8;
const SLOT_OFFSET: usize = 56;
const SLOT_CAPACITY: usize = 60;

// 返回给用户的 56 字节文件信息记录。
// 按小端序逐个字段填入，允许用户输出地址不对齐。
pub(crate) type FileInfoBytes =
    [u8; core::mem::size_of::<abi::oslab_file_info>()];

// MiniFS 操作可能返回的错误类型。
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Error {
    // 镜像头、填充、文件项状态或槽边界不合法。
    Image,
    // 镜像中有重名文件。
    Duplicate,
    // 文件名长度、字符或名称区补零不合法。
    Name,
    // 没有容量合适的空闲普通槽。
    NoSpace,
    // 当前根中没有这个文件。
    NotFound,
    // 新内容超过这个文件所在槽的容量。
    TooLarge,
}

// 一份已经通过检查的 MiniFS 镜像布局。
pub struct MiniFs<'a> {
    // 可读写的完整镜像数据。
    pub(crate) image: &'a mut [u8],
    // 文件项总数，包含空闲项。
    pub(crate) count: usize,
    // 镜像头规定的普通槽容量。
    pub(crate) ordinary_capacity: usize,
}

// 从字节数组的指定偏移读取小端 16 位数。
fn le16(bytes: &[u8], at: usize) -> u16 {
    u16::from_le_bytes(bytes[at..at + 2].try_into().unwrap())
}

// 从字节数组的指定偏移读取小端 32 位数，并转换成 usize。
fn le32(bytes: &[u8], at: usize) -> usize {
    u32::from_le_bytes(
        bytes[at..at + FILE_LENGTH].try_into().unwrap()
    ) as usize
}

// 从字节数组的指定偏移读取小端 64 位数。
fn le64(bytes: &[u8], at: usize) -> u64 {
    u64::from_le_bytes(
        bytes[at..at + FILE_NAME].try_into().unwrap()
    )
}

// 检查一段字节能否作为文件名。长度为 1 到 48 字节，
// 首字节只能是英文字母或数字，后面可以再用点、下划线和短横线。
pub(crate) fn valid_name(name: &[u8]) -> bool {
    !name.is_empty()
        && name.len() <= NAME
        && name[0].is_ascii_alphanumeric()
        && name[1..]
            .iter()
            .all(|byte| {
                byte.is_ascii_alphanumeric()
                    || matches!(byte, b'.' | b'_' | b'-')
            })
}

// 把从 0 开始的槽号换算成镜像内的文件项字节偏移。
fn entry_at(index: usize) -> usize {
    TABLE + index * ENTRY
}

// 从已用文件项中取出有效文件名，跳过名称区末尾的补零。
fn used_name(image: &[u8], index: usize) -> &[u8] {
    let at = entry_at(index);
    &image[at + FILE_NAME..at + FILE_NAME + image[at + 1] as usize]
}

impl<'a> MiniFs<'a> {
    // 检查整张镜像的顺序是：镜像头、文件项表、对齐填充、所有数据槽。
    // 检查过程中不改动镜像内容。全部合法才返回 MiniFs。
    pub fn init(image: &'a mut [u8]) -> Result<Self, Error> {
        // 镜像至少要能容纳完整的 64 字节镜像头。
        if image.len() < HEADER {
            return Err(Error::Image);
        }

        // 核对固定标识、版本、各字段大小、表起点和保留区。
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

        // 总项数和普通槽容量来自镜像头，不能写死成课程镜像的固定值。
        let count = le32(image, 16);
        let ordinary_capacity = le32(image, 20);
        if count == 0
            || ordinary_capacity < ALIGN
            || ordinary_capacity % ALIGN != 0
        {
            return Err(Error::Image);
        }

        // 先计算文件项表的末尾，再向上对齐到 4096 字节。
        let table_end = count
            .checked_mul(ENTRY)
            .and_then(|bytes| TABLE.checked_add(bytes))
            .ok_or(Error::Image)?;
        let data = table_end
            .checked_add(ALIGN - 1)
            .ok_or(Error::Image)?
            / ALIGN
            * ALIGN;

        // 比较镜像头记录的数据区起点、镜像总长度和实际切片长度。
        if data > image.len()
            || le64(image, 32) != data as u64
            || le64(image, 40) != image.len() as u64
        {
            return Err(Error::Image);
        }

        // 文件项表末尾到数据区起点之间的填充必须全部为零。
        if image[table_end..data].iter().any(|byte| *byte != 0) {
            return Err(Error::Image);
        }

        // next 表示下一个槽应当开始的镜像偏移。
        let mut next = data;

        for index in 0..count {
            let at = entry_at(index);
            let entry = &image[at..at + ENTRY];
            let start = le32(entry, SLOT_OFFSET);
            let capacity = le32(entry, SLOT_CAPACITY);

            // 当前槽必须紧接上一个槽，不能有空洞或重叠。
            if start != next
                || capacity < ALIGN
                || capacity % ALIGN != 0
            {
                return Err(Error::Image);
            }

            next = start.checked_add(capacity).ok_or(Error::Image)?;
            if next > image.len() {
                return Err(Error::Image);
            }

            // 空闲项只要求前 56 字节全零，最后 8 字节仍然保存槽信息。
            if entry[0] == abi::MINIFS_ENTRY_STATE_FREE as u8 {
                if entry[..SLOT_OFFSET].iter().any(|byte| *byte != 0) {
                    return Err(Error::Image);
                }
                continue;
            }

            // 已用项只能有状态 1，保留字节必须为零，文件长度不能超过槽容量。
            if entry[0] != abi::MINIFS_ENTRY_STATE_USED as u8
                || entry[2..4].iter().any(|byte| *byte != 0)
                || le32(entry, FILE_LENGTH) > capacity
            {
                return Err(Error::Image);
            }

            // 先确认名称长度，再检查名称字符和名称区剩余补零。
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

            // 和前面所有已用项比较，不允许出现重名。
            for prior in 0..index {
                if image[entry_at(prior)]
                    == abi::MINIFS_ENTRY_STATE_USED as u8
                    && used_name(image, prior)
                        == &entry[FILE_NAME..FILE_NAME + length]
                {
                    return Err(Error::Duplicate);
                }
            }
        }

        // 最后一个槽的末尾必须正好等于镜像末尾，不能多出字节。
        if next != image.len() {
            return Err(Error::Image);
        }

        Ok(Self {
            image,
            count,
            ordinary_capacity,
        })
    }

    // 在当前根中查找 name。名称不合法返回 Error::Name，
    // 合法但不存在返回 Ok(None)，找到则返回 Ok(Some(index))。
    fn find(&self, name: &[u8]) -> Result<Option<usize>, Error> {
        if !valid_name(name) {
            return Err(Error::Name);
        }
        Ok((0..self.count).find(|&index| {
            self.image[entry_at(index)]
                == abi::MINIFS_ENTRY_STATE_USED as u8
                && used_name(self.image, index) == name
        }))
    }

    // 按 name 借用镜像中的文件内容。名称非法返回 Error::Name，
    // 查不到返回 Ok(None)，空文件返回包含空切片的 Ok(Some(...))。
    pub fn lookup(&self, name: &[u8]) -> Result<Option<&[u8]>, Error> {
        let Some(index) = self.find(name)? else {
            return Ok(None);
        };
        let at = entry_at(index);
        let start = le32(self.image, at + SLOT_OFFSET);
        let length = le32(self.image, at + FILE_LENGTH);
        Ok(Some(&self.image[start..start + length]))
    }

    // 按已用槽号 index 生成 56 字节文件信息记录。
    // 前 4 字节是名字长度，接着 4 字节是文件长度，后 48 字节是名字和补零。
    // 记录中不包含槽起点和槽容量，这两项只供内核使用。
    fn info(&self, index: usize) -> FileInfoBytes {
        let name = used_name(self.image, index);
        let at = entry_at(index);
        let mut result = [0u8; core::mem::size_of::<abi::oslab_file_info>()];

        result[..4].copy_from_slice(&(name.len() as u32).to_le_bytes());
        result[4..8].copy_from_slice(
            &self.image[at + FILE_LENGTH..at + FILE_NAME],
        );
        result[8..8 + name.len()].copy_from_slice(name);
        result
    }

    // 从 cursor 指定的槽号开始查找下一个已用文件项。
    // 跳过空槽，遇到空文件仍然返回。找到时返回下一次使用的游标和文件信息，
    // 到目录末尾时返回 None。
    pub fn next_file(
        &self,
        cursor: usize,
    ) -> Option<(usize, FileInfoBytes)> {
        let index = (cursor..self.count).find(|&index| {
            self.image[entry_at(index)]
                == abi::MINIFS_ENTRY_STATE_USED as u8
        })?;
        Some((index + 1, self.info(index)))
    }

    // 按 name 查询文件信息，空文件也会返回完整记录。
    // 名称非法返回 Name，文件不存在返回 NotFound。
    pub fn stat(&self, name: &[u8]) -> Result<FileInfoBytes, Error> {
        let index = self.find(name)?.ok_or(Error::NotFound)?;
        Ok(self.info(index))
    }

    // 按 name 查询文件自己的槽容量，返回可写入的最大字节数。
    // 名称非法或文件不存在分别返回 Name、NotFound。
    pub fn capacity(&self, name: &[u8]) -> Result<usize, Error> {
        let index = self.find(name)?.ok_or(Error::NotFound)?;
        let at = entry_at(index);
        Ok(le32(self.image, at + SLOT_CAPACITY))
    }

    // 把已经检查过的 name 写入指定文件项。只更新名称长度和名称区，
    // 不改变文件内容和槽的位置。
    fn set_name(&mut self, index: usize, name: &[u8]) {
        let at = entry_at(index);
        self.image[at + 1] = name.len() as u8;
        self.image[at + FILE_NAME..at + FILE_NAME + name.len()]
            .copy_from_slice(name);
        // 短名替换长名时清掉旧后缀，保证名称区剩余部分全为零。
        self.image[at + FILE_NAME + name.len()..at + SLOT_OFFSET]
            .fill(0);
    }

    // 把 old 对应的文件名改为 new，成功返回 Ok(())。
    // 名称非法、旧文件不存在、新名字已被别的文件占用，
    // 分别返回 Name、NotFound、Duplicate。
    // 失败时两个文件项都保持原样。
    pub fn rename(
        &mut self,
        old: &[u8],
        new: &[u8],
    ) -> Result<(), Error> {
        // 先把两个名字都检查一遍，再判断旧文件是否存在。
        let source = self.find(old)?;
        let target = self.find(new)?;
        let index = source.ok_or(Error::NotFound)?;

        // 新名字和旧名字相同，或者指向同一个文件项时，直接成功。
        if target == Some(index) {
            return Ok(());
        }

        // 新名字已被另一个文件占用时，不修改任何文件项。
        if target.is_some() {
            return Err(Error::Duplicate);
        }

        // 只改文件名和名称长度，槽位置、槽容量和文件内容都保持不变。
        // set_name 会把名称区剩余位置清零，避免留下旧名字的后缀。
        self.set_name(index, new);
        Ok(())
    }

    // 按 name 新建空文件。名称非法、文件已存在、没有合适空槽分别返回
    // Name、Duplicate、NoSpace。失败时不会占用文件项。
    pub fn create(&mut self, name: &[u8]) -> Result<(), Error> {
        if self.find(name)?.is_some() {
            return Err(Error::Duplicate);
        }

        // 从低槽号向后找空闲且容量等于普通槽容量的槽。
        // 空出来的大槽容量不同，会被跳过。
        let index = (0..self.count)
            .find(|&index| {
                let at = entry_at(index);
                self.image[at] == abi::MINIFS_ENTRY_STATE_FREE as u8
                    && le32(self.image, at + SLOT_CAPACITY)
                        == self.ordinary_capacity
            })
            .ok_or(Error::NoSpace)?;

        // 空闲项的长度本来就是零，这里只需标记占用并写入名称。
        let at = entry_at(index);
        self.image[at] = abi::MINIFS_ENTRY_STATE_USED as u8;
        self.set_name(index, name);
        Ok(())
    }

    // 按 name 删除文件。名称非法或文件不存在分别返回 Name、NotFound。
    pub fn delete(&mut self, name: &[u8]) -> Result<(), Error> {
        let index = self.find(name)?.ok_or(Error::NotFound)?;
        let at = entry_at(index);

        // 只清除文件项前 56 字节的管理信息，保留最后 8 字节的槽起点和容量。
        // 数据区不擦除，但重建文件后长度为 0，旧内容不会被读出。
        self.image[at..at + SLOT_OFFSET].fill(0);
        Ok(())
    }

    // 用 length 个字节整体覆盖 name 对应的文件。
    // 调用者先检查完整源区间，并把实际复制动作作为回调传入。
    // 名称非法、文件不存在、长度超过槽容量分别返回 Name、NotFound、TooLarge。
    // 只有复制回调完成后才更新文件长度。
    pub(crate) fn write_validated(
        &mut self,
        name: &[u8],
        length: usize,
        copy: impl FnOnce(&mut [u8]),
    ) -> Result<(), Error> {
        let index = self.find(name)?.ok_or(Error::NotFound)?;
        let at = entry_at(index);
        let capacity = le32(self.image, at + SLOT_CAPACITY);

        if length > capacity {
            return Err(Error::TooLarge);
        }

        let start = le32(self.image, at + SLOT_OFFSET);
        copy(&mut self.image[start..start + length]);

        // 容量字段是 32 位，上面的上限检查保证长度可以放进 32 位。
        self.image[at + FILE_LENGTH..at + FILE_NAME]
            .copy_from_slice(&(length as u32).to_le_bytes());
        Ok(())
    }
}