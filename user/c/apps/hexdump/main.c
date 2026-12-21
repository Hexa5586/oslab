/* SPDX-License-Identifier: MIT */
#include "../command.h"

/* 左列是 8 位十六进制字节偏移，中间各组两个数字，右边显示可打印的 ASCII。 */
static bool show_row(uint32_t offset, uint32_t count) {
  static const char hex[] = "0123456789abcdef";
  char row[8 + 2 + 16 * 3 + 2 + 16 + 2];
  size_t used = 0;
  for (int shift = 28; shift >= 0; shift -= 4)
    row[used++] = hex[(offset >> shift) & 15];
  row[used++] = ' ';
  row[used++] = ' ';
  for (unsigned i = 0; i < 16; ++i) {
    /* 最后一行可以不足 16 字节，空缺处填空格，不能再读文件。 */
    if (i < count) {
      uint8_t byte = file_bytes[offset + i];
      row[used++] = hex[byte >> 4];
      row[used++] = hex[byte & 15];
    } else {
      row[used++] = ' ';
      row[used++] = ' ';
    }
    row[used++] = ' ';
  }
  row[used++] = ' ';
  row[used++] = '|';
  for (unsigned i = 0; i < count; ++i) {
    uint8_t byte = file_bytes[offset + i];
    row[used++] = byte >= ' ' && byte <= '~' ? (char)byte : '.';
  }
  row[used++] = '|';
  row[used++] = '\n';
  return oslab_write_all(row, used);
}

int main(int argc, char **argv) {
  uint32_t limit = UINT32_MAX;
  if (argc != 2 && !(argc == 4 && oslab_strcmp(argv[1], "-n") == 0 &&
                     parse_count(argv[2], UINT32_MAX, &limit)))
    return usage("hexdump [-n BYTES] NAME");
  int64_t length = read_file("hexdump", argv[argc - 1]);
  if (length < 0) return 1;
  /* file_read 一次读完，-n 只限制显示的字节数。 */
  if (length < limit) limit = (uint32_t)length;
  for (uint32_t offset = 0; offset < limit; offset += 16) {
    uint32_t left = limit - offset;
    if (!show_row(offset, left < 16 ? left : 16)) return 1;
  }
  return 0;
}
