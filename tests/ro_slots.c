/*
 * Verify that __storeld_slot_bases is locked PROT_READ before main() starts.
 * Writing to it must raise SIGSEGV.
 */
#include <cow.h>
#include <stdint.h>

extern uint64_t __storeld_slot_bases[];

int main(void) {
  /* Confirm the slot table works for calls before attempting a forbidden write. */
  moo();
  volatile uint64_t *slot0 = (volatile uint64_t *)&__storeld_slot_bases[0];
  *slot0 = 0xdeadbeefdeadbeefull;
  return 0;
}
