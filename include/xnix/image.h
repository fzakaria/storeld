/*
 * The on-disk format of one store path, as the CPU sees a store path.
 *
 * An image is a flat, position-independent memory image. The header
 * sits at offset 0 and every offset in the header counts from there.
 * Nothing in an image is patched at load time: the import table names
 * a callee as (reference slot, offset), and both numbers are fixed
 * when the store path is built.
 *
 * The identity of an image is the SHA-256 of its file bytes. A
 * reference names another image by that hash, so the hash of a root
 * image pins the bytes of its whole closure.
 */
#ifndef XNIX_IMAGE_H
#define XNIX_IMAGE_H

#include <stdint.h>

#define XNIX_IMAGE_MAGIC "XNIXIMG1"
#define XNIX_CLOSURE_MAGIC "XNIXCLO1"
#define XNIX_MAGIC_SIZE 8
#define XNIX_HASH_SIZE 32

/* What an image is to the machine that loads the image. */
enum xnix_kind {
  /* Code and data that run in user mode: a library or a program. */
  XNIX_KIND_STORE_PATH = 0,
  /* The system call interface. An import of this image is a system call. */
  XNIX_KIND_KERNEL = 1,
};

struct xnix_header {
  char magic[XNIX_MAGIC_SIZE];
  /* One of enum xnix_kind. */
  uint32_t kind;
  /* Bytes in the file: header, text, read-only data, data. */
  uint32_t file_size;
  /* Bytes in memory: file_size plus zeroed data. */
  uint32_t mem_size;
  /* The first ro_size bytes are read and execute only, the rest read and write. */
  uint32_t ro_size;
  /* Offset of the export that starts a root image, or 0 for a library. */
  uint32_t entry;
  uint32_t nrefs;
  uint32_t refs_off;
  uint32_t nimports;
  uint32_t imports_off;
  uint32_t nexports;
  uint32_t exports_off;
  /* Offset of the image's own store path, NUL-terminated. */
  uint32_t name_off;
};

/* One reference: slot i of a store path is the i-th of these. */
struct xnix_ref {
  /* SHA-256 of the referenced image. */
  uint8_t hash[XNIX_HASH_SIZE];
  /* Offset of the referenced store path, NUL-terminated. */
  uint32_t path_off;
};

/* One import: the operand of xcall and xtail indexes these. */
struct xnix_import {
  /* Index into the references of the importing image. */
  uint16_t slot;
  uint16_t reserved;
  /* Offset of the callee in the referenced image, or a system call number. */
  uint32_t offset;
  /* Offset of the symbol name, NUL-terminated. Only reports read the name. */
  uint32_t name_off;
};

/* One export: an offset an xcall is allowed to land on. */
struct xnix_export {
  uint32_t offset;
  uint32_t name_off;
};

/* A closure is the header below, then count images, root first. */
struct xnix_closure_header {
  char magic[XNIX_MAGIC_SIZE];
  uint32_t count;
  uint32_t total_size;
};

/* Each image in a closure follows one of these and is padded to 8 bytes. */
struct xnix_closure_entry {
  uint32_t size;
  uint32_t reserved;
};

#define XNIX_CLOSURE_ALIGN 8

/* System call numbers: the "offsets" of the kernel image's exports. */
enum xnix_syscall {
  XNIX_SYS_WRITE = 0,
  XNIX_SYS_EXEC = 1,
  XNIX_SYS_COUNT,
};

/* What a caller finds in a0 when the callee was stopped by a fault. */
#define XNIX_EFAULT (-1L)

#endif
