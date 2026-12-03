/*
 * Minimal Linux syscall runtime for demo and benchmark store paths.
 * Compiles cleanly for both x86_64 and aarch64 Linux as either an storeld
 * store-path image or a standard ELF shared library.
 */
#include "libc.h"

#include <stdint.h>

static long last_error;

struct linux_timespec {
  int64_t tv_sec;
  int64_t tv_nsec;
};

#if defined(__x86_64__)
#define SYS_read 0
#define SYS_write 1
#define SYS_close 3
#define SYS_clock_gettime 228
#define SYS_openat 257

static inline long linux_sys1(long n, long a1) {
  long ret;
  __asm__ volatile("syscall" : "=a"(ret) : "a"(n), "D"(a1) : "rcx", "r11", "memory");
  return ret;
}

static inline long linux_sys2(long n, long a1, long a2) {
  long ret;
  __asm__ volatile("syscall" : "=a"(ret) : "a"(n), "D"(a1), "S"(a2) : "rcx", "r11", "memory");
  return ret;
}

static inline long linux_sys3(long n, long a1, long a2, long a3) {
  long ret;
  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1), "S"(a2), "d"(a3)
                   : "rcx", "r11", "memory");
  return ret;
}

static inline long linux_sys4(long n, long a1, long a2, long a3, long a4) {
  long ret;
  register long r10 __asm__("r10") = a4;
  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10)
                   : "rcx", "r11", "memory");
  return ret;
}

#elif defined(__aarch64__)
#define SYS_openat 56
#define SYS_close 57
#define SYS_read 63
#define SYS_write 64
#define SYS_clock_gettime 113

static inline long linux_sys1(long n, long a1) {
  register long x8 __asm__("x8") = n;
  register long x0 __asm__("x0") = a1;
  __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8) : "memory");
  return x0;
}

static inline long linux_sys2(long n, long a1, long a2) {
  register long x8 __asm__("x8") = n;
  register long x0 __asm__("x0") = a1;
  register long x1 __asm__("x1") = a2;
  __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1) : "memory");
  return x0;
}

static inline long linux_sys3(long n, long a1, long a2, long a3) {
  register long x8 __asm__("x8") = n;
  register long x0 __asm__("x0") = a1;
  register long x1 __asm__("x1") = a2;
  register long x2 __asm__("x2") = a3;
  __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory");
  return x0;
}

static inline long linux_sys4(long n, long a1, long a2, long a3, long a4) {
  register long x8 __asm__("x8") = n;
  register long x0 __asm__("x0") = a1;
  register long x1 __asm__("x1") = a2;
  register long x2 __asm__("x2") = a3;
  register long x3 __asm__("x3") = a4;
  __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3) : "memory");
  return x0;
}
#else
#error "Unsupported architecture"
#endif

long write_out(const char *text, unsigned long len) {
  long res = linux_sys3(SYS_write, 1, (long)text, (long)len);
  if (res < 0) {
    last_error = res;
  }
  return res;
}

long run_shell(const char *command, unsigned long len) {
  static const char PREFIX[] = "libc: run_shell(\"";
  static const char SUFFIX[] = "\")\n";
  write_out(PREFIX, sizeof(PREFIX) - 1);
  write_out(command, len);
  write_out(SUFFIX, sizeof(SUFFIX) - 1);
  return 0;
}

long last_errno(void) { return last_error; }

void *memcpy(void *to, const void *from, unsigned long len) {
  char *out = to;
  const char *in = from;
  for (unsigned long i = 0; i < len; i++) {
    out[i] = in[i];
  }
  return to;
}

unsigned long strlen(const char *text) {
  unsigned long len = 0;
  while (text[len] != '\0') {
    len++;
  }
  return len;
}

long puts(const char *text) { return write_out(text, strlen(text)); }

long print_file(const char *path) {
  long fd = linux_sys4(SYS_openat, -100 /* AT_FDCWD */, (long)path, 0 /* O_RDONLY */, 0);
  if (fd < 0) {
    last_error = fd;
    return fd;
  }
  char buf[512];
  for (;;) {
    long n = linux_sys3(SYS_read, fd, (long)buf, sizeof buf);
    if (n <= 0) {
      break;
    }
    write_out(buf, (unsigned long)n);
  }
  linux_sys1(SYS_close, fd);
  return 0;
}

unsigned long now_ns(void) {
  struct linux_timespec ts;
  linux_sys2(SYS_clock_gettime, 1 /* CLOCK_MONOTONIC */, (long)&ts);
  return (unsigned long)ts.tv_sec * 1000000000ul + (unsigned long)ts.tv_nsec;
}
