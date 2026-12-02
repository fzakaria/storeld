/* The monitor's console: a UART, and the switch that ends the run. */
#ifndef MONITOR_CONSOLE_H
#define MONITOR_CONSOLE_H

#include <stdint.h>

void console_char(char c);
void console_str(const char *s);
void console_bytes(const char *bytes, unsigned long len);
void console_dec(unsigned long value);
/* Print value as 0x and 8 hex digits, the width of every address here. */
void console_addr(uintptr_t value);
/* Print the first len bytes of a hash as hex. */
void console_hash(const uint8_t *hash, unsigned long len);

/* How a run ends, as the exit status of QEMU. */
enum power { POWER_OK = 0, POWER_ERROR = 1 };

__attribute__((noreturn)) void console_poweroff(enum power status);

#endif
