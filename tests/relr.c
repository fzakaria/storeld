/*
 * Exercises ELF DT_RELR intra-image relative relocations + Full RELRO:
 *   1. Global const string pointer table in .data.rel.ro (patched & locked RO)
 *   2. Global function pointer / vtable holding BOTH a local function pointer
 *      and a cross-library imported function pointer (moo -> libcow.so)
 *   3. Mutable global pointer in .data (patched & remains writable at runtime)
 */
#include "cow.h"
#include "libc.h"

static long local_ping(void) {
  puts("relr: local_fn");
  return 0;
}

/* Non-static + volatile indices prevent -O2 from constant-folding the RELR tables. */
const char *const msgs[] = {
    "relr: ok",
    "relr: relro",
};

long (*const ops[])(void) = {
    local_ping,
    moo,
};

const char *mutable_msg = "relr: rw";

int main(void) {
  volatile int zero = 0;
  volatile int one = 1;
  puts(msgs[zero]);
  puts(msgs[one]);
  ops[zero]();
  ops[one]();
  puts(mutable_msg);
  mutable_msg = "relr: rw mutated";
  puts(mutable_msg);
  return 0;
}
