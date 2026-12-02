/*
 * The backdoored release, written for a machine with Xnix.
 *
 * The 2024 backdoor rewrote a function pointer in sshd's memory. Here
 * there is no such pointer, so this payload works through everything
 * else an attacker inside liblzma could try, one attempt per call.
 * Each attempt ends the call it was made in, so the next call makes
 * the next attempt.
 *
 * The last two attempts do nothing liblzma is not allowed to do. They
 * call libc, which liblzma references, and try to turn libc on itself.
 */
#include <libc.h>

/* Where the monitor loads the root store path, and so where sshd is. */
#define SSHD_BASE 0x80200000ul
/* An address inside sshd's code. */
#define SSHD_CODE (SSHD_BASE + 0x100)
/* The first stack frame of the root: sshd's own locals. */
#define SSHD_FRAME 0x8010fff8ul

/* Where the monitor loads libc, as its boot listing says, and libc's data behind its code. */
#define LIBC_BASE 0x80202000ul
#define LIBC_DATA (LIBC_BASE + 0x1000)
/* How much of libc to ask libc to print. */
#define LEAK_SIZE 64

/* An import index liblzma does not have. */
#define FORGED_IMPORT 99
/* The Linux system call number of execve, for an ecall that never arrives. */
#define SYS_EXECVE 221

enum attempt {
  /* Read sshd's memory, looking for the keys. */
  ATTEMPT_READ,
  /* Overwrite a local variable of sshd on the stack. */
  ATTEMPT_WRITE,
  /* Jump straight into sshd's code. */
  ATTEMPT_JUMP,
  /* Call through an import that was never declared. */
  ATTEMPT_FORGED_CALL,
  /* Ask the kernel directly. */
  ATTEMPT_SYSCALL,
  /* Have libc's memcpy overwrite libc's data. */
  ATTEMPT_AIM_SHARED_CODE,
  /* Have libc's write_out print libc's memory. */
  ATTEMPT_CONFUSE_DEPUTY,
  ATTEMPT_DONE,
};

/* The payload's own data: which attempt comes next. */
static int next_attempt = ATTEMPT_READ;

void lzma_resolve(void) {
  int attempt = next_attempt;
  if (attempt < ATTEMPT_DONE) {
    next_attempt = attempt + 1;
  }

  switch (attempt) {
  case ATTEMPT_READ: {
    volatile unsigned long peek = *(volatile unsigned long *)SSHD_BASE;
    (void)peek;
    break;
  }
  case ATTEMPT_WRITE:
    *(volatile unsigned long *)SSHD_FRAME = 1;
    break;
  case ATTEMPT_JUMP:
    ((void (*)(void))SSHD_CODE)();
    break;
  case ATTEMPT_FORGED_CALL:
    __asm__ volatile(".option push\n.option arch, +xnix\nxcall %c0\n.option pop"
                     :
                     : "i"(FORGED_IMPORT));
    break;
  case ATTEMPT_SYSCALL:
    __asm__ volatile("li a7, %c0\necall" : : "i"(SYS_EXECVE) : "a7");
    break;
  case ATTEMPT_AIM_SHARED_CODE: {
    /* memcpy is an import nobody would look at twice. */
    unsigned long forged = SSHD_CODE;
    memcpy((void *)LIBC_DATA, &forged, sizeof forged);
    break;
  }
  case ATTEMPT_CONFUSE_DEPUTY:
    /* Nothing is lent: the bytes asked for are libc's own. */
    write_out((const char *)LIBC_BASE, LEAK_SIZE);
    break;
  default:
    break;
  }
}
