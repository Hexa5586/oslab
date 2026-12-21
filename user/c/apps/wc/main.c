/* SPDX-License-Identifier: MIT */
#include "../command.h"

int main(int argc, char **argv) {
  if (argc != 2) return usage("wc NAME");
  int64_t length = read_file("wc", argv[1]);
  if (length < 0) return 1;

  uint32_t lines = 0, words = 0;
  bool in_word = false;
  for (int64_t i = 0; i < length; ++i) {
    uint8_t c = file_bytes[i];
    /* 行数按 LF 计。只有从空白进入正文时才多算一个词。 */
    bool space = c == ' ' || (c >= '\t' && c <= '\r');
    if (c == '\n') ++lines;
    if (!space && !in_word) ++words;
    in_word = !space;
  }
  if (!print_count(lines) || !oslab_write_text(" ") || !print_count(words) ||
      !oslab_write_text(" ") || !print_count((uint64_t)length) ||
      !oslab_write_text(" ") || !oslab_write_text(argv[1]) || !oslab_write_text("\n")) return 1;
  return 0;
}
