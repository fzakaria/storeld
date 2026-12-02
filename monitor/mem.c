#include "mem.h"

void *memset(void *to, int value, unsigned long len) {
  unsigned char *out = to;
  for (unsigned long i = 0; i < len; i++) {
    out[i] = (unsigned char)value;
  }
  return to;
}

void *memcpy(void *to, const void *from, unsigned long len) {
  unsigned char *out = to;
  const unsigned char *in = from;
  for (unsigned long i = 0; i < len; i++) {
    out[i] = in[i];
  }
  return to;
}

int memcmp(const void *a, const void *b, unsigned long len) {
  const unsigned char *x = a;
  const unsigned char *y = b;
  for (unsigned long i = 0; i < len; i++) {
    if (x[i] != y[i]) {
      return x[i] - y[i];
    }
  }
  return 0;
}
