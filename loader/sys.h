/*
 * Minimal freestanding Linux syscall wrappers for x86_64 and aarch64.
 * Keeps storeld-run completely self-contained with zero libc or ld.so dependency.
 */
#ifndef STORELD_LOADER_SYS_H
#define STORELD_LOADER_SYS_H

#include <stddef.h>
#include <stdint.h>

#define AT_FDCWD (-100)
#define O_RDONLY 0
#define SEEK_SET 0
#define SEEK_END 2

#define PROT_NONE 0x0
#define PROT_READ 0x1
#define PROT_WRITE 0x2
#define PROT_EXEC 0x4

#define MAP_PRIVATE 0x02
#define MAP_FIXED 0x10
#define MAP_ANONYMOUS 0x20

#define CLOCK_MONOTONIC 1

struct storeld_timespec {
  int64_t tv_sec;
  int64_t tv_nsec;
};

#if defined(__x86_64__)

#define STORELD_HOST_ARCH 1u /* STORELD_ARCH_X86_64 */

#define SYS_read 0
#define SYS_write 1
#define SYS_close 3
#define SYS_lseek 8
#define SYS_mmap 9
#define SYS_mprotect 10
#define SYS_munmap 11
#define SYS_clock_gettime 228
#define SYS_exit_group 231
#define SYS_openat 257

static inline long syscall1(long n, long a1) {
  long ret;
  __asm__ volatile("syscall" : "=a"(ret) : "a"(n), "D"(a1) : "rcx", "r11", "memory");
  return ret;
}

static inline long syscall2(long n, long a1, long a2) {
  long ret;
  __asm__ volatile("syscall" : "=a"(ret) : "a"(n), "D"(a1), "S"(a2) : "rcx", "r11", "memory");
  return ret;
}

static inline long syscall3(long n, long a1, long a2, long a3) {
  long ret;
  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1), "S"(a2), "d"(a3)
                   : "rcx", "r11", "memory");
  return ret;
}

static inline long syscall4(long n, long a1, long a2, long a3, long a4) {
  long ret;
  register long r10 __asm__("r10") = a4;
  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10)
                   : "rcx", "r11", "memory");
  return ret;
}

static inline long syscall6(long n, long a1, long a2, long a3, long a4, long a5, long a6) {
  long ret;
  register long r10 __asm__("r10") = a4;
  register long r8 __asm__("r8") = a5;
  register long r9 __asm__("r9") = a6;
  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10), "r"(r8), "r"(r9)
                   : "rcx", "r11", "memory");
  return ret;
}

#elif defined(__aarch64__)

#define STORELD_HOST_ARCH 2u /* STORELD_ARCH_AARCH64 */

#define SYS_openat 56
#define SYS_close 57
#define SYS_lseek 62
#define SYS_read 63
#define SYS_write 64
#define SYS_exit_group 94
#define SYS_clock_gettime 113
#define SYS_munmap 215
#define SYS_mmap 222
#define SYS_mprotect 226

static inline long syscall1(long n, long a1) {
  register long x8 __asm__("x8") = n;
  register long x0 __asm__("x0") = a1;
  __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8) : "memory");
  return x0;
}

static inline long syscall2(long n, long a1, long a2) {
  register long x8 __asm__("x8") = n;
  register long x0 __asm__("x0") = a1;
  register long x1 __asm__("x1") = a2;
  __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1) : "memory");
  return x0;
}

static inline long syscall3(long n, long a1, long a2, long a3) {
  register long x8 __asm__("x8") = n;
  register long x0 __asm__("x0") = a1;
  register long x1 __asm__("x1") = a2;
  register long x2 __asm__("x2") = a3;
  __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory");
  return x0;
}

static inline long syscall4(long n, long a1, long a2, long a3, long a4) {
  register long x8 __asm__("x8") = n;
  register long x0 __asm__("x0") = a1;
  register long x1 __asm__("x1") = a2;
  register long x2 __asm__("x2") = a3;
  register long x3 __asm__("x3") = a4;
  __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3) : "memory");
  return x0;
}

static inline long syscall6(long n, long a1, long a2, long a3, long a4, long a5, long a6) {
  register long x8 __asm__("x8") = n;
  register long x0 __asm__("x0") = a1;
  register long x1 __asm__("x1") = a2;
  register long x2 __asm__("x2") = a3;
  register long x3 __asm__("x3") = a4;
  register long x4 __asm__("x4") = a5;
  register long x5 __asm__("x5") = a6;
  __asm__ volatile("svc #0"
                   : "+r"(x0)
                   : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5)
                   : "memory");
  return x0;
}

#else
#error "Unsupported architecture: storeld-run targets x86_64 and aarch64 Linux"
#endif

static inline long sys_open_ro(const char *path) {
  return syscall4(SYS_openat, AT_FDCWD, (long)path, O_RDONLY, 0);
}

static inline long sys_close(int fd) { return syscall1(SYS_close, fd); }

static inline long sys_read(int fd, void *buf, size_t len) {
  return syscall3(SYS_read, fd, (long)buf, (long)len);
}

static inline long sys_write(int fd, const void *buf, size_t len) {
  return syscall3(SYS_write, fd, (long)buf, (long)len);
}

static inline long sys_lseek(int fd, long off, int whence) {
  return syscall3(SYS_lseek, fd, off, whence);
}

static inline void *sys_mmap(void *addr, size_t len, int prot, int flags, int fd, long off) {
  return (void *)syscall6(SYS_mmap, (long)addr, (long)len, prot, flags, fd, off);
}

static inline int sys_mmap_failed(const void *p) { return (uintptr_t)p >= (uintptr_t)-4095L; }

static inline long sys_mprotect(void *addr, size_t len, int prot) {
  return syscall3(SYS_mprotect, (long)addr, (long)len, prot);
}

static inline long sys_munmap(void *addr, size_t len) {
  return syscall2(SYS_munmap, (long)addr, (long)len);
}

static inline long sys_clock_gettime(int clk, struct storeld_timespec *ts) {
  return syscall2(SYS_clock_gettime, clk, (long)ts);
}

__attribute__((noreturn)) static inline void sys_exit(int code) {
  syscall1(SYS_exit_group, code);
  __builtin_unreachable();
}

#endif
