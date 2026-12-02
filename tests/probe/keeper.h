/*
 * The other store path of the probe: a library that leaves marks on
 * the stack, looks for marks, and breaks two rules on request.
 */
#ifndef PROBE_KEEPER_H
#define PROBE_KEEPER_H

/* The byte a mark is made of, and how many of them make a mark. */
#define MARK_BYTE 0xa5
#define MARK_SIZE 1024

/* How far below a frame count_marks_below looks. */
#define SEARCH_SIZE 4096

/* How much stack keeper_dig uses: many times what a call starts with. */
#define DEEP_SIZE (3 * 4096)

/* Fill MARK_SIZE bytes of this store path's stack with MARK_BYTE and return. */
long keeper_leave_mark(void);

/* Fill DEEP_SIZE bytes of this store path's stack with MARK_BYTE and return how many. */
long keeper_dig(void);

/* How many MARK_BYTE bytes are in the SEARCH_SIZE bytes of stack below this call. */
long keeper_find_marks(void);

/* The value of register s1 as this store path found it. */
long keeper_read_s1(void);

/* Move sp above this store path's stack window, then call libc. */
long keeper_climb(void);

/* Shared code: call libc while running as the caller. */
long keeper_call_from_shared(void);

#endif
