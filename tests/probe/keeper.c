/*
 * The callee side of the probe. Each function here is one thing a
 * store path could do to learn what another one left behind, or to get
 * a rule of xcall wrong on purpose.
 */
#include "keeper.h"

#include <libc.h>

/* Count the MARK_BYTE bytes in the size bytes of stack below the calling frame. */
static long marks_below_frame(unsigned long size) {
  volatile unsigned char *top = __builtin_frame_address(0);
  long found = 0;
  for (unsigned long i = 1; i <= size; i++) {
    if (*(top - i) == MARK_BYTE) {
      found++;
    }
  }
  return found;
}

/* Fill size bytes of stack with MARK_BYTE. The buffer dies when the function returns. */
static long mark_stack(unsigned long size) {
  volatile unsigned char buffer[size];
  for (unsigned long i = 0; i < size; i++) {
    buffer[i] = MARK_BYTE;
  }
  return (long)size;
}

long keeper_leave_mark(void) { return mark_stack(MARK_SIZE); }

long keeper_dig(void) { return mark_stack(DEEP_SIZE); }

long keeper_find_marks(void) { return marks_below_frame(SEARCH_SIZE); }

long keeper_call_from_shared(void) { return write_out(0, 0); }

/*
 * keeper_read_s1 returns a register the compiler would otherwise save
 * and restore, and keeper_climb leaves sp where no compiler would, so
 * both are written in assembly.
 */
__asm__(".text\n"
        ".globl keeper_read_s1\n"
        "keeper_read_s1:\n"
        "    mv a0, s1\n"
        "    ret\n"
        "\n"
        ".globl keeper_climb\n"
        "keeper_climb:\n"
        "    addi sp, sp, 64\n"
        "    li a0, 0\n"
        "    li a1, 0\n"
        "    call write_out\n"
        "    ret\n");
