/*
 * libsystemd: checksums status messages with liblzma and writes them out.
 * Plain C, zero storeld annotations.
 */
#include "sd.h"

#include <libc.h>
#include <lzma.h>

#define LINE_SIZE 64
static const char PREFIX[] = "systemd: ";
#define PREFIX_LEN (sizeof PREFIX - 1)
#define NEWLINE_LEN 1

long sd_notify(const char *state, unsigned long len) {
  if (len > LINE_SIZE - PREFIX_LEN - NEWLINE_LEN) {
    len = LINE_SIZE - PREFIX_LEN - NEWLINE_LEN;
  }

  (void)lzma_crc32(state, len);

  char line[LINE_SIZE];
  memcpy(line, PREFIX, PREFIX_LEN);
  memcpy(line + PREFIX_LEN, state, len);
  line[PREFIX_LEN + len] = '\n';

  return write_out(line, PREFIX_LEN + len + NEWLINE_LEN);
}
