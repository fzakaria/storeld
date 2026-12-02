/* The one question sshd asks libcrypto. */
#ifndef DEMO_CRYPTO_H
#define DEMO_CRYPTO_H

/*
 * Whether key is the key on file for user. The caller lends both
 * strings. Returns 1 for yes and 0 for no.
 */
long crypto_verify(const char *user, const char *key);

#endif
