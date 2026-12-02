/* A global offset table with one entry. */
#ifndef DEMO_GOT_H
#define DEMO_GOT_H

enum got_slot { GOT_CRYPTO_VERIFY, GOT_SIZE };

struct got_entry {
  long (*function)(const char *user, const char *key);
};

extern struct got_entry got[GOT_SIZE];

#endif
