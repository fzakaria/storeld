/*
 * What a C program needs to call across store paths.
 *
 * Calls need nothing from this header: the build generates a one
 * instruction stub per imported symbol. Memory is different. A callee
 * can touch its own image and the stack below its caller, and nothing
 * else, so a caller that passes a pointer has to lend the bytes behind
 * the pointer first.
 */
#ifndef XNIX_H
#define XNIX_H

#include <xnix/image.h>

/*
 * A build with XNIX_LEGACY links every library into one store path,
 * the way a process is one address space today. No call crosses a
 * boundary there, so there is nothing to lend to.
 */
#ifdef XNIX_LEGACY

static inline void xlend(const void *base, unsigned long len) {
  (void)base;
  (void)len;
}

static inline void xlendw(void *base, unsigned long len) {
  (void)base;
  (void)len;
}

#else

/* Lend len bytes at base to the next callee, read-only, until the callee returns. */
static inline void xlend(const void *base, unsigned long len) {
  __asm__ volatile(".option push\n.option arch, +xnix\nxlend %0, %1\n.option pop"
                   :
                   : "r"(base), "r"(len));
}

/* Lend len bytes at base to the next callee, writable, until the callee returns. */
static inline void xlendw(void *base, unsigned long len) {
  __asm__ volatile(".option push\n.option arch, +xnix\nxlendw %0, %1\n.option pop"
                   :
                   : "r"(base), "r"(len)
                   : "memory");
}

#endif

#endif
