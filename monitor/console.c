#include "console.h"

#include "layout.h"

#define HEX_DIGITS "0123456789abcdef"
#define ADDR_HEX_DIGITS 8
#define BITS_PER_HEX_DIGIT 4
#define HEX_DIGIT_MASK 0xfu
#define DEC_BASE 10
#define DEC_MAX_DIGITS 20

void console_char(char c) { *(volatile uint8_t *)UART_BASE = (uint8_t)c; }

void console_str(const char *s) {
  for (; *s != '\0'; s++) {
    console_char(*s);
  }
}

void console_bytes(const char *bytes, unsigned long len) {
  for (unsigned long i = 0; i < len; i++) {
    console_char(bytes[i]);
  }
}

void console_dec(unsigned long value) {
  char digits[DEC_MAX_DIGITS];
  int count = 0;

  /* Collect the digits least significant first. */
  do {
    digits[count++] = (char)('0' + value % DEC_BASE);
    value /= DEC_BASE;
  } while (value != 0);

  while (count > 0) {
    console_char(digits[--count]);
  }
}

void console_addr(uintptr_t value) {
  console_str("0x");
  for (int digit = ADDR_HEX_DIGITS - 1; digit >= 0; digit--) {
    console_char(HEX_DIGITS[(value >> (digit * BITS_PER_HEX_DIGIT)) & HEX_DIGIT_MASK]);
  }
}

void console_hash(const uint8_t *hash, unsigned long len) {
  for (unsigned long i = 0; i < len; i++) {
    console_char(HEX_DIGITS[hash[i] >> BITS_PER_HEX_DIGIT]);
    console_char(HEX_DIGITS[hash[i] & HEX_DIGIT_MASK]);
  }
}

void console_poweroff(enum power status) {
  uint32_t command = POWER_PASS;
  if (status != POWER_OK) {
    command = POWER_FAIL | ((uint32_t)status << POWER_CODE_SHIFT);
  }

  *(volatile uint32_t *)POWER_BASE = command;

  /* The write above stops QEMU. Real hardware would need this loop. */
  for (;;) {
    __asm__ volatile("wfi");
  }
}
