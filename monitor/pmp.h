/*
 * Physical memory protection: what user mode may touch right now.
 *
 * PMP is the stand-in for the memory half of the extension. A core
 * with Xnix in silicon would check a load against the running store
 * path directly; this prototype reprograms the PMP registers on every
 * call and return, the way an operating system reloads a page table
 * on a context switch.
 */
#ifndef MONITOR_PMP_H
#define MONITOR_PMP_H

#include <stdint.h>

#include "store.h"

/* What a borrower may do with lent memory. */
enum lend_access { LEND_READ, LEND_READ_WRITE };

/* A range of memory lent to a callee for the length of one call. */
struct lend {
  uintptr_t base;
  uintptr_t end;
  enum lend_access access;
};

/*
 * QEMU's virt machine has 16 PMP entries. A store path's image takes
 * three, the stack window two, shared code two, and a lend two.
 */
#define PMP_MAX_LENDS 4

/* The stack user mode may touch right now: [low, top). */
struct stack_window {
  uintptr_t low;
  uintptr_t top;
};

/*
 * Let user mode reach the image of path, the stack window, the lends,
 * and nothing else. If shared is not null, user mode may also read and
 * execute the read-only part of shared: the code of a shared call.
 */
void pmp_enter(const struct store_path *path, struct stack_window stack, const struct lend *lends,
               unsigned lend_count, const struct store_path *shared);

#endif
