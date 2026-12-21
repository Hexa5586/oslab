/* SPDX-License-Identifier: MIT */
#include <stddef.h>
#include <stdint.h>
#include "oslab/string.h"

void *oslab_memcpy(void *destination, const void *source, size_t length) {
  unsigned char *out = destination;
  const unsigned char *in = source;
  for (size_t i = 0; i < length; ++i) out[i] = in[i];
  return destination;
}

void *oslab_memmove(void *destination, const void *source, size_t length) {
  unsigned char *out = destination;
  const unsigned char *in = source;
  if ((uintptr_t)out < (uintptr_t)in) {
    for (size_t i = 0; i < length; ++i) out[i] = in[i];
  } else if ((uintptr_t)out > (uintptr_t)in) {
    for (size_t i = length; i != 0; --i) out[i - 1] = in[i - 1];
  }
  return destination;
}

void *oslab_memset(void *destination, int value, size_t length) {
  unsigned char *out = destination;
  for (size_t i = 0; i < length; ++i) out[i] = (unsigned char)value;
  return destination;
}

int oslab_memcmp(const void *left, const void *right, size_t length) {
  const unsigned char *a = left;
  const unsigned char *b = right;
  for (size_t i = 0; i < length; ++i) {
    if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
  }
  return 0;
}

size_t oslab_strlen(const char *string) {
  size_t length = 0;
  while (string[length] != '\0') ++length;
  return length;
}

int oslab_strcmp(const char *left, const char *right) {
  size_t i = 0;
  while (left[i] != '\0' && left[i] == right[i]) ++i;
  unsigned char a = (unsigned char)left[i];
  unsigned char b = (unsigned char)right[i];
  return a == b ? 0 : (a < b ? -1 : 1);
}
