/*
 * libcrypto: plain C, zero storeld-specific annotations.
 */
#include "crypto.h"

#define USER_SIZE 8
#define KEY_SIZE 48
#define AUTHORIZED_COUNT 1

struct authorized_key {
  char user[USER_SIZE];
  char key[KEY_SIZE];
};

static const struct authorized_key AUTHORIZED[AUTHORIZED_COUNT] = {
    {"alice", "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5 alice@laptop"},
};

static int same_n(const char *expected, const char *actual, unsigned long len) {
  unsigned long i = 0;
  while (i < len && expected[i] != '\0' && expected[i] == actual[i]) {
    i++;
  }
  return expected[i] == '\0' && (i == len || actual[i] == '\0');
}

long crypto_verify(const char *user, unsigned long user_len, const char *key,
                   unsigned long key_len) {
  for (int i = 0; i < AUTHORIZED_COUNT; i++) {
    if (same_n(AUTHORIZED[i].user, user, user_len) && same_n(AUTHORIZED[i].key, key, key_len)) {
      return 1;
    }
  }
  return 0;
}
