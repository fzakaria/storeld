/*
 * libcrypto references nothing: no libc, no kernel. All the store path
 * can do is compare the bytes the caller lent against the keys in its
 * own data and return an answer.
 */
#include "crypto.h"

#include <xnix.h>

#define USER_SIZE 8
#define KEY_SIZE 48
#define AUTHORIZED_COUNT 1

struct authorized_key {
  char user[USER_SIZE];
  char key[KEY_SIZE];
};

/* The keys on file. Arrays, not pointers, so the image needs no relocation. */
static const struct authorized_key AUTHORIZED[AUTHORIZED_COUNT] = {
    {"alice", "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5 alice@laptop"},
};

static int same(const char *a, const char *b) {
  while (*a != '\0' && *a == *b) {
    a++;
    b++;
  }
  return *a == *b;
}

long crypto_verify(const char *user, unsigned long user_len, const char *key,
                   unsigned long key_len) {
  /*
   * The keys on file are in this store path's own memory. A caller
   * that passed their address as key would have a key compared with
   * itself, and be let in. Only bytes the caller lent are compared.
   */
  xcheck(user, user_len);
  xcheck(key, key_len);

  for (int i = 0; i < AUTHORIZED_COUNT; i++) {
    if (same(AUTHORIZED[i].user, user) && same(AUTHORIZED[i].key, key)) {
      return 1;
    }
  }
  return 0;
}
