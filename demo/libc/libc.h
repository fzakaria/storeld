/*
 * A C library of three functions.
 *
 * write_out and run_shell are the calls that cross into libc's store
 * path. puts and system are inline, so they run in the caller: they
 * measure the string with the caller's own authority, lend exactly
 * those bytes, and then cross.
 */
#ifndef DEMO_LIBC_H
#define DEMO_LIBC_H

#include <xnix.h>

/* Write len bytes at text to the console. The caller lends the bytes. */
long write_out(const char *text, unsigned long len);

/* Run command as a shell would. The caller lends the bytes. */
long run_shell(const char *command, unsigned long len);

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
