/* 各个小程序都有只读段、已初始化数据和 BSS。 */
static const char marker[] = "SCHD";
static volatile unsigned char initialized = 1;
static volatile unsigned char zero_filled;

void oslab_workload_anchor(void) {
  zero_filled = (unsigned char)marker[initialized];
}
