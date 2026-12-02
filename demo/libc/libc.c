/*
 * libc's side of the two calls. libc is the only store path in the
 * demo that references the kernel, so these two functions are the only
 * way any code reaches a system call.
 */
#include "libc.h"

#include <kernel.h>

long write_out(const char *text, unsigned long len) { return sys_write(text, len); }

long run_shell(const char *command, unsigned long len) { return sys_exec(command, len); }
