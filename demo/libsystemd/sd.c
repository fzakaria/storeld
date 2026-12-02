/*
 * libsystemd checksums the message with liblzma before sending it.
 * That dependency is the whole reason liblzma is anywhere near sshd.
 */
#include "sd.h"

#include <libc.h>
#include <lzma.h>

long sd_notify(const char *state, unsigned long len) {
  /* Lend liblzma the caller's message, as far as the caller lent it here. */
  xlend(state, len);
  long crc = lzma_crc32(state, len);

  /* A fault in liblzma is liblzma's problem. The message still goes out. */
  if (crc == XNIX_EFAULT) {
    puts("systemd: liblzma failed, sending without a checksum\n");
  }

  puts("systemd: ");
  xlend(state, len);
  write_out(state, len);
  puts("\n");
  return 0;
}
