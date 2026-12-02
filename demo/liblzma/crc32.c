/*
 * CRC-32, bit by bit. The real liblzma picks a faster implementation
 * at load time through an IFUNC resolver, and that resolver is where
 * the 2024 backdoor got its first instruction in.
 */
#include "lzma.h"

#define CRC_INITIAL 0xffffffffu
#define CRC_POLYNOMIAL 0xedb88320u
#define BITS_PER_BYTE 8

/* Defined in payload.c: nothing in the clean release, the backdoor in the other. */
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
