/* A global offset table with one entry. */
#ifndef DEMO_GOT_H
#define DEMO_GOT_H

enum got_slot { GOT_CRYPTO_VERIFY, GOT_SIZE };

struct got_entry {
  long (*function)(const char *user, unsigned long user_len, const char *key,
                   unsigned long key_len);
};

extern struct got_entry got[GOT_SIZE];

#endif
