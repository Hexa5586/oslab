/* 普通无参任务，用于真实装满任务表并正常join归还槽位。 */
static const unsigned input = 1;
static volatile unsigned data = 1;
int main(void) {
  const unsigned *p = &input;
  __asm__ volatile("" : "+r"(p));
  return (int)(*p - data);
}
