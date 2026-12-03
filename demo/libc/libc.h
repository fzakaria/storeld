/*
 * Minimal freestanding Linux C library store path (x86_64 and aarch64).
 * Nothing here knows about storeld: callers invoke ordinary C functions.
 */
#ifndef DEMO_LIBC_H
#define DEMO_LIBC_H

long write_out(const char *text, unsigned long len);
long run_shell(const char *command, unsigned long len);
long last_errno(void);
void *memcpy(void *to, const void *from, unsigned long len);
unsigned long strlen(const char *text);
long puts(const char *text);
long print_file(const char *path);
unsigned long now_ns(void);

#endif
