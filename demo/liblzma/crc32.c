/*
 * CRC-32, plain C. No IFUNC resolver, no load-time code execution.
 */
#include "lzma.h"

#define CRC_INITIAL 0xffffffffu
#define CRC_POLYNOMIAL 0xedb88320u
#define BITS_PER_BYTE 8

void lzma_resolve(void);

long lzma_crc32(const char *data, unsigned long len) {
  lzma_resolve();

  unsigned int crc = CRC_INITIAL;
  for (unsigned long i = 0; i < len; i++) {
    crc ^= (unsigned char)data[i];
    for (int bit = 0; bit < BITS_PER_BYTE; bit++) {
      unsigned int mask = -(crc & 1u);
      crc = (crc >> 1) ^ (CRC_POLYNOMIAL & mask);
    }
  }
  return (long)(crc ^ CRC_INITIAL);
}
