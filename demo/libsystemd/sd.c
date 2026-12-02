/*
 * libsystemd checksums the message with liblzma before sending it.
 * That dependency is the whole reason liblzma is anywhere near sshd.
 */
#include "sd.h"

#include <libc.h>
#include <lzma.h>

/* The longest line sd_notify writes, and what every line starts and ends with. */
#define LINE_SIZE 64
static const char PREFIX[] = "systemd: ";
#define PREFIX_LEN (sizeof PREFIX - 1)
#define NEWLINE_LEN 1

long sd_notify(const char *state, unsigned long len) {
  /* Use the message only as far as the caller lent it. */
  xcheck(state, len);
  if (len > LINE_SIZE - PREFIX_LEN - NEWLINE_LEN) {
    len = LINE_SIZE - PREFIX_LEN - NEWLINE_LEN;
  }

  /* Lend liblzma the caller's message, as far as the caller lent it here. */
  xlend(state, len);
  long crc = lzma_crc32(state, len);

  /* A fault in liblzma is liblzma's problem. The message still goes out. */
  if (crc == XNIX_EFAULT) {
    puts("systemd: liblzma failed, sending without a checksum\n");
  }

  /*
   * Build the line on this stack. memcpy is libc's code running as
   * libsystemd: it reads what sshd lent and writes this frame, and
   * nothing is lent to libc for it.
   */
  char line[LINE_SIZE];
  memcpy(line, PREFIX, PREFIX_LEN);
  memcpy(line + PREFIX_LEN, state, len);
  line[PREFIX_LEN + len] = '\n';

  unsigned long line_len = PREFIX_LEN + len + NEWLINE_LEN;
  xlend(line, line_len);
  write_out(line, line_len);
  return 0;
}
