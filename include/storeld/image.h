/*
 * The on-disk and in-memory format of one Nix store path as an storeld image.
 *
 * Instead of ELF dynamic linking (symbol tables, hash tables, per-symbol GOT
 * entries patched by ld.so at every startup), an storeld image links at the
 * granularity of a store path:
 *
 *   1. [0, ro_size)              R-X  Header, references (SHA-256 + Nix store
 *                                     path), immutable import/export tables,
 *                                     import stubs, .text, .rodata. Mapped
 *                                     read-only and shared across all processes.
 *   2. [slots_off, slots_off +   R--  One 8-byte base address per referenced
 *       slots_size)                   store path (NOT per symbol). Written once
 *                                     at load time, then mprotect'd PROT_READ
 *                                     before any user code runs. Absent when
 *                                     nrefs == 0.
 *   3. [rw_off, mem_size)        RW-  Ordinary writable .data and .bss.
 *
 * Load-time work scales with O(store paths), not O(imported symbols).
 * The identity of an image is the SHA-256 of its file bytes [0, file_size).
 * Because the header embeds the SHA-256 of every reference, the root hash
 * cryptographically pins every byte of its closure.
 */
#ifndef STORELD_IMAGE_H
#define STORELD_IMAGE_H

#include <stdint.h>

#define STORELD_IMAGE_MAGIC "STORELD1"
#define STORELD_MAGIC_SIZE 8
#define STORELD_HASH_SIZE 32
#define STORELD_PAGE_SIZE 4096u

enum storeld_arch {
  STORELD_ARCH_X86_64 = 1,
  STORELD_ARCH_AARCH64 = 2,
};

struct storeld_header {
  char magic[STORELD_MAGIC_SIZE];
  /* One of enum storeld_arch. */
  uint32_t arch;
  /* Reserved flags (0). */
  uint32_t flags;
  /* Exact length of the image file on disk. */
  uint32_t file_size;
  /* Total virtual address span mapped in memory (page-aligned). */
  uint32_t mem_size;
  /* End of the read-only + executable segment (page-aligned). */
  uint32_t ro_size;
  /* Offset of the slot base table (ro_size if nrefs > 0, else 0). */
  uint32_t slots_off;
  /* Size of the slot base table in bytes (page-aligned, 0 if nrefs == 0). */
  uint32_t slots_size;
  /* Offset of writable .data/.bss (ro_size + slots_size, page-aligned). */
  uint32_t rw_off;
  /* Offset of the entry point in a root image, or 0 for a library. */
  uint32_t entry;
  uint32_t nrefs;
  uint32_t refs_off;
  uint32_t nimports;
  uint32_t imports_off;
  uint32_t nexports;
  uint32_t exports_off;
  /* Offset of the image's own Nix store path, NUL-terminated. */
  uint32_t name_off;
};

/* One reference: slot i of a store path is the i-th of these. */
struct storeld_ref {
  /* SHA-256 of the referenced image file. */
  uint8_t hash[STORELD_HASH_SIZE];
  /* Offset of the referenced image file path in /nix/store, NUL-terminated. */
  uint32_t path_off;
};

/* One import: resolved once at build time to (slot, offset). */
struct storeld_import {
  /* Index into refs[] and __storeld_slot_bases[]. */
  uint16_t slot;
  uint16_t flags;
  /* Byte offset of the exported symbol inside the referenced image. */
  uint32_t offset;
  /* Offset of the symbol name, NUL-terminated (for audit/diff). */
  uint32_t name_off;
};

/* One export: read by downstream store paths at build time. */
struct storeld_export {
  uint32_t offset;
  uint32_t name_off;
};

#endif
