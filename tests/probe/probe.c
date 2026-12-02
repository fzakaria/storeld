/*
 * The probe: a root store path that tests the rules a working program
 * never trips over.
 *
 * Each test prints one line. A line that ends in "clean" or "denied"
 * is the rule holding, and tests/probe.expect lists the lines.
 */
#include <keeper.h>
#include <libc.h>

/* The value put in s1 for the callee to look for. */
#define SECRET 0x5ec2e7

/* A stack that holds this few marks or fewer holds none: a stray byte can match. */
#define STRAY_MARKS 8

/* Put SECRET in s1 and call keeper_read_s1. Defined in assembly below. */
long call_with_secret_in_s1(void);

__asm__(".text\n"
        ".globl call_with_secret_in_s1\n"
        "call_with_secret_in_s1:\n"
        "    addi sp, sp, -16\n"
        "    sd ra, 8(sp)\n"
        "    sd s1, 0(sp)\n"
        "    li s1, 0x5ec2e7\n"
        "    call keeper_read_s1\n"
        "    ld s1, 0(sp)\n"
        "    ld ra, 8(sp)\n"
        "    addi sp, sp, 16\n"
        "    ret\n");

/* Count the MARK_BYTE bytes in the size bytes of stack below the calling frame. */
__attribute__((noinline)) static long marks_below_frame(unsigned long size) {
  volatile unsigned char *top = __builtin_frame_address(0);
  long found = 0;
  for (unsigned long i = 1; i <= size; i++) {
    if (*(top - i) == MARK_BYTE) {
      found++;
    }
  }
  return found;
}

/* Fill MARK_SIZE bytes of the root's own stack with MARK_BYTE. */
__attribute__((noinline)) static void leave_mark(void) {
  volatile unsigned char buffer[MARK_SIZE];
  for (unsigned long i = 0; i < MARK_SIZE; i++) {
    buffer[i] = MARK_BYTE;
  }
}

static void report(const char *what, const char *verdict) {
  puts("probe: ");
  puts(what);
  puts(": ");
  puts(verdict);
  puts("\n");
}

/* Report whether a count of marks is none. */
static void report_marks(const char *what, long marks) {
  report(what, marks <= STRAY_MARKS ? "clean" : "DIRTY");
}

/* Report whether a call was stopped by a fault. */
static void report_denied(const char *what, long result) {
  report(what, result == XNIX_EFAULT ? "denied" : "ALLOWED");
}

int main(void) {
  /* A callee writes its stack and returns. The caller looks at that stack. */
  keeper_leave_mark();
  report_marks("the stack a callee left, read by its caller", marks_below_frame(SEARCH_SIZE));

  /* A callee writes its stack and returns. The next callee looks. */
  keeper_leave_mark();
  report_marks("the stack a callee left, read by the next callee", keeper_find_marks());

  /* The caller writes its own stack below sp. A callee looks. */
  leave_mark();
  report_marks("the stack a caller left, read by its callee", keeper_find_marks());

  /* A callee uses far more stack than a call starts with. */
  long dug = keeper_dig();
  report("a callee that uses three pages of stack", dug == DEEP_SIZE ? "runs" : "FAILS");
  report_marks("the three pages, read by the caller", marks_below_frame(DEEP_SIZE));

  /* A callee-saved register holds a secret across a call. */
  long seen = call_with_secret_in_s1();
  report("a callee-saved register, read by the callee", seen == SECRET ? "DIRTY" : "clean");

  /* A callee moves sp into its caller's frames and calls on. */
  report_denied("an xcall with sp above the stack window", keeper_climb());

  /* Shared code calls another store path. */
  report_denied("an xcall from shared code", keeper_call_from_shared());

  return 0;
}
