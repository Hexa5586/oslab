/* Keep the read-only and writable load segments present in tiny public workloads. */
static const char marker[] = "APP_ABI";
static volatile unsigned char initialized = 1;
static volatile unsigned char zero_filled;

void app_abi_anchor(void) {
  zero_filled = (unsigned char)marker[initialized];
}
