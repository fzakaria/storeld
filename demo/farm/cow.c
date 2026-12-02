/*
 * libcow: one function. It is the smallest library there could be,
 * and with farm.c the smallest closure: a program, a library, and the
 * libc that the library prints through.
 */
#include "cow.h"

#include <libc.h>

long moo(void) { return puts("moo\n"); }
