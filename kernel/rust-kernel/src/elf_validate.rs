use crate::abi;
use crate::platform;
use alloc::vec::Vec;

const ELF_HEADER: usize = 64;
const PROGRAM_HEADER: usize = 56;
const MAX_HEADERS: usize = 16;
const PAGE: usize = 4096;
const USER_START: usize = 0x10000;

const PT_NULL: u32 = 0;
const PT_LOAD: u32 = 1;
const PT_PHDR: u32 = 6;
const PT_GNU_STACK: u32 = 0x6474_e551;

const PERM_READ: u64 = 1 | 8;
const PERM_READ_WRITE: u64 = 1 | 2 | 8;
const PERM_READ_EXECUTE: u64 = 1 | 4 | 8;

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Error;

#[derive(Clone, Copy, Debug)]
pub struct Segment {
    pub offset: usize,
    pub file_size: usize,
    pub va: usize,
    pub page_end: usize,
    pub permissions: u64,
}

#[derive(Debug)]
pub struct Image {
    pub entry: usize,
    pub loads: Vec<Segment>,
}

fn u16_at(bytes: &[u8], offset: usize) -> u16 {
    u16::from_le_bytes(bytes[offset..offset + 2].try_into().unwrap())
}

fn u32_at(bytes: &[u8], offset: usize) -> u32 {
    u32::from_le_bytes(bytes[offset..offset + 4].try_into().unwrap())
}

fn word_at(bytes: &[u8], offset: usize) -> usize {
    u64::from_le_bytes(bytes[offset..offset + 8].try_into().unwrap()) as usize
}

fn read_segment(header: &[u8], file_len: usize) -> Result<Segment, Error> {
    let permissions = match u32_at(header, 4) {
        4 => PERM_READ,
        5 => PERM_READ_EXECUTE,
        6 => PERM_READ_WRITE,
        _ => return Err(Error),
    };

    let offset = word_at(header, 8);
    let va = word_at(header, 16);
    let file_size = word_at(header, 32);
    let memory_size = word_at(header, 40);
    let align = word_at(header, 48);

    if file_size > memory_size
        || memory_size == 0
        || offset.checked_add(file_size).ok_or(Error)? > file_len
    {
        return Err(Error);
    }

    let end = va.checked_add(memory_size).ok_or(Error)?;
    if va < USER_START
        || end > abi::BRK_MAXIMUM as usize
        || va % PAGE != 0
    {
        return Err(Error);
    }

    if align > 1 && (!align.is_power_of_two() || va % align != offset % align) {
        return Err(Error);
    }

    let page_end = end.div_ceil(PAGE) * PAGE;
    let device_pages = [
        platform::RTC_BASE as usize,
        platform::UART0_BASE as usize,
    ];
    if device_pages
        .iter()
        .any(|&pa| (va..page_end).contains(&pa))
    {
        return Err(Error);
    }

    Ok(Segment {
        offset,
        file_size,
        va,
        page_end,
        permissions,
    })
}

pub fn parse(file: &[u8]) -> Result<Image, Error> {
    if file.len() < ELF_HEADER
        || file[..7] != *b"\x7fELF\x02\x01\x01"
        || u16_at(file, 16) != 2
        || u16_at(file, 18) != 243
        || u32_at(file, 20) != 1
        || u16_at(file, 52) as usize != ELF_HEADER
        || u16_at(file, 54) as usize != PROGRAM_HEADER
    {
        return Err(Error);
    }

    let entry = word_at(file, 24);
    let start = word_at(file, 32);
    let count = u16_at(file, 56) as usize;

    if !(1..=MAX_HEADERS).contains(&count) || start < ELF_HEADER {
        return Err(Error);
    }

    let table_end = start
        .checked_add(count * PROGRAM_HEADER)
        .ok_or(Error)?;
    let headers = file.get(start..table_end).ok_or(Error)?;

    let mut loads = Vec::new();

    for header in headers.chunks_exact(PROGRAM_HEADER) {
        match u32_at(header, 0) {
            PT_NULL | PT_PHDR | PT_GNU_STACK => continue,
            PT_LOAD => {}
            _ => return Err(Error),
        }

        let segment = read_segment(header, file.len())?;
        if loads
            .last()
            .is_some_and(|prev: &Segment| prev.page_end > segment.va)
        {
            return Err(Error);
        }
        loads.push(segment);
    }

    let in_code = loads.iter().any(|s| {
        s.permissions == PERM_READ_EXECUTE
            && (s.va..s.va + s.file_size).contains(&entry)
    });

    if entry % 2 != 0 || !in_code {
        return Err(Error);
    }

    Ok(Image { entry, loads })
}