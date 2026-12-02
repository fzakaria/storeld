/* The one function libsystemd wants from liblzma. */
#ifndef DEMO_LZMA_H
#define DEMO_LZMA_H

/* CRC-32 of len bytes at data. The caller lends the bytes. */
long lzma_crc32(const char *data, unsigned long len);

#endif
