/* SPDX-License-Identifier: MIT */
#include "../command.h"

int main(int argc, char **argv) {
  if (argc != 3) return usage("grep TEXT NAME");
  int64_t bytes = read_file("grep", argv[2]);
  if (bytes < 0) return 1;

  size_t length = (size_t)bytes;
  size_t pattern = oslab_strlen(argv[1]);
  bool found = false;
  for (size_t start = 0; start < length;) {
    /* 文件可以含有零字节。用 LF 分行，比较时不越过行末。 */
    size_t end = start;
    while (end < length && file_bytes[end] != '\n') ++end;
    for (size_t i = start; i + pattern <= end; ++i) {
      if (oslab_memcmp(file_bytes + i, argv[1], pattern) != 0) continue;
      if (!oslab_write_all(file_bytes + start, end - start) || !oslab_write_text("\n"))
        return 1;
      found = true;
      break;  /* 同一行匹配多次也只打印一次。 */
    }
    start = end + 1;
  }
  return found ? 0 : 1;
}
