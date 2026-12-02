/*
 * How a call to another library works without Xnix: through a table
 * of function pointers that the dynamic linker fills in at startup.
 * The table has to be writable for the linker to do that, and whoever
 * writes the table last decides what "crypto_verify" means.
 */
#include <crypto.h>
#include <libc.h>

#include "got.h"

struct got_entry got[GOT_SIZE];

/* What the dynamic linker does before main: bind each name to an address. */
static void bind_symbols(void) {
  if (got[GOT_CRYPTO_VERIFY].function != 0) {
    return;
  }
  got[GOT_CRYPTO_VERIFY].function = crypto_verify;
}

long verify(const char *user, const char *key) {
  bind_symbols();
  return got[GOT_CRYPTO_VERIFY].function(user, strlen(user) + 1, key, strlen(key) + 1);
}
