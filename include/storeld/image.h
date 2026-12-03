/*
 * The .storeld metadata section format for store-path-linked ELF binaries.
 *
 * Every storeld library or executable is a standard Linux PIE/DSO ELF64 file
 * (ET_DYN) with zero .dynsym, zero .rela.plt, zero .got, and zero ld.so:
 *
 *   - Executables carry PT_INTERP = /nix/store/.../bin/storeld-run so the
 *     Linux kernel maps them and invokes storeld-run natively on execve().
 *   - A custom OS-specific program header (STORELD_PT_STORELD) locates the
 *     read-only .storeld section inside the first R-X PT_LOAD segment.
 *   - All offsets inside struct storeld_header (and its child tables) are
 *     relative to __storeld_header so every link-time offset is 100% PIC-safe.
 *   - Intra-image relative relocations (e.g., global pointer tables, .data.rel.ro,
 *     and C++ vtables) are packed by ld.lld into standard .relr.dyn and applied
 *     by storeld-run in a compact `+= base` pass before user code runs.
 *   - .data.rel.ro and .storeld.slots share a page-aligned RELRO PT_LOAD segment
 *     that is populated at load time and immediately mprotect'd PROT_READ before
 *     any user instruction executes.
 *
 * Cross-library binding scales with O(store paths), not O(imported symbols).
 * The identity of an image is the SHA-256 of its entire ELF file on disk.
 */
#ifndef STORELD_IMAGE_H
#define STORELD_IMAGE_H

#include <stdint.h>

#define STORELD_IMAGE_MAGIC "STORELD1"
#define STORELD_MAGIC_SIZE 8
#define STORELD_HASH_SIZE 32
#define STORELD_PAGE_SIZE 4096u

/* OS-specific ELF program header type (PT_LOOS..PT_HIOS) for .storeld. */
#define STORELD_PT_STORELD 0x6574534cu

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
  /* Offset of __storeld_slot_bases relative to __storeld_header (0 if nrefs == 0). */
  uint32_t slots_off;
  /* Page-aligned RELRO region (.data.rel.ro + .storeld.slots) locked PROT_READ before main(). */
  uint32_t relro_off;
  uint32_t relro_size;
  /* Packed ELF DT_RELR relative relocations (.relr.dyn), relative to __storeld_header. */
  uint32_t relr_off;
  uint32_t relr_size;
  /* Offset of the entry point relative to __storeld_header, or 0 for a library. */
  uint32_t entry;
  /* All table and string offsets below are relative to __storeld_header. */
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
  /* SHA-256 of the referenced ELF image file on disk. */
  uint8_t hash[STORELD_HASH_SIZE];
  /* Offset of the referenced ELF path in /nix/store, relative to __storeld_header. */
  uint32_t path_off;
};

/* One import: resolved once at build time to (slot, target ELF vaddr). */
struct storeld_import {
  /* Index into refs[] and __storeld_slot_bases[]. */
  uint16_t slot;
  uint16_t flags;
  /* Target symbol's ELF vaddr (offset from the referenced ELF's load base). */
  uint32_t offset;
  /* Offset of the symbol name, relative to __storeld_header (for audit/diff). */
  uint32_t name_off;
};

/* One export: read by downstream store paths at build time. */
struct storeld_export {
  /* Exported function offset relative to __storeld_header. */
  uint32_t offset;
  /* Offset of the symbol name, relative to __storeld_header. */
  uint32_t name_off;
};

#endif
