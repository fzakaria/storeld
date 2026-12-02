/*
 * On Xnix a call to libcrypto is one instruction with nothing to
 * overwrite: the stub for crypto_verify is `xtail`, and its operand
 * indexes a table that is part of sshd's hashed, read-only image.
 */
#include <crypto.h>
#include <libc.h>

long verify(const char *user, const char *key) {
  /* A string and its NUL. */
  unsigned long user_len = strlen(user) + 1;
  unsigned long key_len = strlen(key) + 1;

  xlend(user, user_len);
  xlend(key, key_len);
  return crypto_verify(user, user_len, key, key_len);
}
