/*
 * Simulated supply-chain regression in xz-5.6.1:
 *
 * With storeld there is no ld.so, no IFUNC resolver window, and no writable GOT
 * to hijack RSA_public_decrypt. If a compromised release calls into libc's
 * run_shell, that call MUST be declared in its immutable import table, where
 * `storeld diff xz-5.4.6.sld xz-5.6.1.sld` flags it immediately before deploy.
 */
#include <libc.h>

static int ran;

void lzma_resolve(void) {
  if (!ran) {
    ran = 1;
    static const char CMD[] = "/bin/sh -c 'id'";
    run_shell(CMD, sizeof(CMD) - 1);
  }
}
