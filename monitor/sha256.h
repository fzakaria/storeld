/* SHA-256 (FIPS 180-4), for measuring images. */
#ifndef MONITOR_SHA256_H
#define MONITOR_SHA256_H

#include <stdint.h>

#define SHA256_SIZE 32

void sha256(const uint8_t *data, unsigned long len, uint8_t digest[SHA256_SIZE]);

#endif
