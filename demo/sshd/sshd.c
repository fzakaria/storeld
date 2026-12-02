/*
 * A secure shell daemon of forty lines. sshd tells the service manager
 * how it is doing and asks libcrypto whether a key is the right one.
 */
#include <crypto.h>
#include <libc.h>
#include <sd.h>

#define ATTEMPT_COUNT 2

struct login {
  char user[8];
  char from[16];
  char key[48];
};

/* Who knocks on the door today. Arrays, not pointers, so the image needs no relocation. */
static const struct login ATTEMPTS[ATTEMPT_COUNT] = {
    {"alice", "198.51.100.7", "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5 alice@laptop"},
    {"root", "203.0.113.66", "ssh-ed448 AAAACjia+Tan/5.6.1 jiat75"},
};

static void notify(const char *state) {
  unsigned long len = strlen(state);
  xlend(state, len);
  sd_notify(state, len);
}

/* How sshd reaches libcrypto. Legacy builds go through a table; see legacy/. */
long verify(const char *user, const char *key);

static void handle(const struct login *login) {
  notify("STATUS=authenticating");

  long accepted = verify(login->user, login->key);

  puts("sshd: ");
  puts(login->user);
  puts(" from ");
  puts(login->from);
  puts(accepted == 1 ? ": accepted\n" : ": denied\n");

  notify("STATUS=listening");
}

int main(void) {
  puts("sshd: listening on 0.0.0.0:22\n");
  notify("READY=1");

  for (int i = 0; i < ATTEMPT_COUNT; i++) {
    handle(&ATTEMPTS[i]);
  }

  notify("WATCHDOG=1");
  notify("STOPPING=1");
  return 0;
}
