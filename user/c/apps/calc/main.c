/* SPDX-License-Identifier: MIT */
#include "../command.h"

/* 允许输入 -2147483648。先在 64 位里还原符号，两个操作数的乘积也能放下。 */
static bool operand(const char *text, int64_t *out) {
  bool negative = *text == '-';
  if (negative || *text == '+') ++text;
  uint32_t n;
  if (!parse_count(text, negative ? 2147483648U : 2147483647U, &n)) return false;
  *out = negative ? -(int64_t)n : (int64_t)n;
  return true;
}

int main(int argc, char **argv) {
  int64_t a, b, result;
  const char *syntax = "calc A OP B  (OP: + - x / %, signed 32-bit integers)";
  if (argc != 4 || !operand(argv[1], &a) || !operand(argv[3], &b) ||
      oslab_strlen(argv[2]) != 1) return usage(syntax);

  char op = argv[2][0];
  if ((op == '/' || op == '%') && b == 0) {
    oslab_write_text("calc: division by zero\n");
    return 1;
  }
  switch (op) {
    case '+': result = a + b; break;
    case '-': result = a - b; break;
    case 'x': result = a * b; break;  /* shell 把星号列为保留字符。 */
    case '/': result = a / b; break;
    case '%': result = a % b; break;
    default: return usage(syntax);
  }
  if (result < 0) {
    if (!oslab_write_text("-")) return 1;
    result = -result;
  }
  return print_count((uint64_t)result) && oslab_write_text("\n") ? 0 : 1;
}
