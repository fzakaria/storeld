/*
 * Plain C wrapper calling into libcrypto.
 */
#include <crypto.h>
#include <libc.h>

long verify(const char *user, const char *key) {
  return crypto_verify(user, strlen(user), key, strlen(key));
}
