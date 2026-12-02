/*
 * On Xnix a call to libcrypto is one instruction with nothing to
 * overwrite: the stub for crypto_verify is `xtail`, and its operand
 * indexes a table that is part of sshd's hashed, read-only image.
 */
#include <crypto.h>
#include <libc.h>

long verify(const char *user, const char *key) {
  xlend(user, strlen(user) + 1);
  xlend(key, strlen(key) + 1);
  return crypto_verify(user, key);
}
