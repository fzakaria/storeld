/*
 * libc's side of the calls. libc is the only store path in the demo
 * that references the kernel, so write_out and run_shell are the only
 * way any code reaches a system call.
 *
 * Both take a pointer from the caller and hand the pointer to the
 * kernel. The kernel checks a buffer against the store path that made
 * the system call, which is libc, so a caller that passed an address
 * inside libc would have libc's own memory written to the console.
 * xcheck stops the call unless the caller lent the bytes.
 */
#include "libc.h"

#include <kernel.h>

/* What the last system call that failed returned: libc's errno, and libc's only data. */
static long last_error;

/* Remember a failure for last_errno, and pass the result on. */
static long remember(long result) {
  if (result < 0) {
    last_error = result;
  }
  return result;
}

long write_out(const char *text, unsigned long len) {
  xcheck(text, len);
  return remember(sys_write(text, len));
}

long run_shell(const char *command, unsigned long len) {
  xcheck(command, len);
  return remember(sys_exec(command, len));
}

long last_errno(void) { return last_error; }

void *memcpy(void *to, const void *from, unsigned long len) {
  char *out = to;
  const char *in = from;
  for (unsigned long i = 0; i < len; i++) {
    out[i] = in[i];
  }
  return to;
}
