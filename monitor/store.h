/*
 * The store table: every store path in memory, and what each one may
 * reach.
 *
 * In hardware the store table would sit beside the page table, and a
 * closure lookaside buffer would cache its answers the way a TLB
 * caches page table walks.
 */
#ifndef MONITOR_STORE_H
#define MONITOR_STORE_H

#include <stdint.h>
#include <xnix/image.h>

#define STORE_MAX_PATHS 16
#define STORE_MAX_REFS 8

struct store_path {
  /* The image, at the address the image runs from. */
  const struct xnix_header *header;
  uintptr_t base;
  /* SHA-256 of the image file: the identity references use. */
  uint8_t hash[XNIX_HASH_SIZE];
  /* refs[slot] is the store path that slot of the header's references names. */
  const struct store_path *refs[STORE_MAX_REFS];
};

/* Why a closure was refused. */
enum store_error {
  STORE_OK = 0,
  STORE_BAD_CLOSURE,
  STORE_BAD_IMAGE,
  STORE_TOO_MANY,
  STORE_OUT_OF_MEMORY,
  STORE_MISSING_REFERENCE,
};

/* Make the system call interface a store path that images can reference. */
void store_add_kernel(const uint8_t *image, unsigned long size);

/*
 * Measure and load every image of the closure, then resolve every
 * reference by hash. On failure the reason has been printed.
 */
enum store_error store_load_closure(const uint8_t *closure);

/* The root: the first image of the closure. */
const struct store_path *store_root(void);

unsigned store_count(void);
const struct store_path *store_at(unsigned index);

/* The store path whose image contains addr, or a null pointer. */
const struct store_path *store_owner(uintptr_t addr);

const char *store_name(const struct store_path *path);
const struct xnix_import *store_imports(const struct store_path *path);
const char *store_import_name(const struct store_path *path, const struct xnix_import *import);

/* The first address past the read-and-execute part of the image. */
uintptr_t store_ro_end(const struct store_path *path);
/* The first address past the image, rounded up to a page. */
uintptr_t store_end(const struct store_path *path);

#endif
