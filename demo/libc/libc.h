/*
 * A C library of five functions.
 *
 * write_out, run_shell and last_errno cross into libc's store path:
 * only libc references the kernel, and the error is libc's data. puts and system are inline, so they run
 * in the caller: they measure the string with the caller's own
 * authority, lend exactly those bytes, and then cross.
 *
 * memcpy is shared code. The instructions are libc's and the memory is
 * the caller's, so a caller lends nothing to use memcpy, and memcpy
 * cannot be pointed at anything of libc's.
 */
#ifndef DEMO_LIBC_H
#define DEMO_LIBC_H

#include <xnix.h>

/* Write len bytes at text to the console. The caller lends the bytes. */
long write_out(const char *text, unsigned long len);

/* Run command as a shell would. The caller lends the bytes. */
long run_shell(const char *command, unsigned long len);

/* What the last write_out or run_shell that failed returned. */
long last_errno(void);

/* Copy len bytes from one place to another, both of them the caller's to touch. */
void *memcpy(void *to, const void *from, unsigned long len);

static inline unsigned long strlen(const char *text) {
  unsigned long len = 0;
  while (text[len] != '\0') {
    len++;
  }
  return len;
}

static inline int streq(const char *a, const char *b) {
  while (*a != '\0' && *a == *b) {
    a++;
    b++;
  }
  return *a == *b;
}

static inline long puts(const char *text) {
  unsigned long len = strlen(text);
  xlend(text, len);
  return write_out(text, len);
}

static inline long system(const char *command) {
  unsigned long len = strlen(command);
  xlend(command, len);
  return run_shell(command, len);
}

#endif
