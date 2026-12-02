/* The one question sshd asks libcrypto. */
#ifndef DEMO_CRYPTO_H
#define DEMO_CRYPTO_H

/*
 * Whether key is the key on file for user. The caller lends both
 * strings, and each length counts the string's NUL. Returns 1 for yes
 * and 0 for no.
 */
long crypto_verify(const char *user, unsigned long user_len, const char *key,
                   unsigned long key_len);

#endif
