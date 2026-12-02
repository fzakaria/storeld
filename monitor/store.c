#include "store.h"

#include "console.h"
#include "layout.h"
#include "mem.h"
#include "riscv.h"
#include "sha256.h"

static struct store_path paths[STORE_MAX_PATHS];
static unsigned path_count;

/* The root is the first image of the closure, which may not be paths[0]. */
static const struct store_path *root;

/* Where the next image goes. A page is left unmapped between images. */
static uintptr_t next_base = STORE_BASE;

/* Whether count records of record_size bytes at offset fit in size bytes. */
static int table_fits(uint32_t offset, uint32_t count, unsigned long record_size, uint32_t size) {
  if (offset > size) {
    return 0;
  }
  return count <= (size - offset) / record_size;
}

/* Whether the header describes an image that fits in size bytes of file. */
static int header_is_sane(const struct xnix_header *header, unsigned long size) {
  if (size < sizeof *header) {
    return 0;
  }
  if (memcmp(header->magic, XNIX_IMAGE_MAGIC, XNIX_MAGIC_SIZE) != 0) {
    return 0;
  }

  /* The three sizes nest: read-only part, file, memory. */
  if (header->file_size != size || header->mem_size < header->file_size) {
    return 0;
  }
  if (header->ro_size > header->file_size || header->ro_size % PAGE_SIZE != 0) {
    return 0;
  }

  /* The tables and the name lie in the read-only part. */
  uint32_t limit = header->ro_size;
  if (header->nrefs > STORE_MAX_REFS) {
    return 0;
  }
  if (!table_fits(header->refs_off, header->nrefs, sizeof(struct xnix_ref), limit)) {
    return 0;
  }
  if (!table_fits(header->imports_off, header->nimports, sizeof(struct xnix_import), limit)) {
    return 0;
  }
  if (!table_fits(header->exports_off, header->nexports, sizeof(struct xnix_export), limit)) {
    return 0;
  }
  if (header->name_off >= limit || header->entry >= limit) {
    return 0;
  }

  /* Every import goes through a slot the image has. */
  const struct xnix_import *imports =
      (const struct xnix_import *)((const uint8_t *)header + header->imports_off);
  for (uint32_t i = 0; i < header->nimports; i++) {
    if (imports[i].slot >= header->nrefs) {
      return 0;
    }
  }
  return 1;
}

static const struct store_path *find_by_hash(const uint8_t *hash) {
  for (unsigned i = 0; i < path_count; i++) {
    if (memcmp(paths[i].hash, hash, XNIX_HASH_SIZE) == 0) {
      return &paths[i];
    }
  }
  return 0;
}

void store_add_kernel(const uint8_t *image, unsigned long size) {
  /* The kernel image has no code to map, so the image stays where the monitor holds it. */
  struct store_path *path = &paths[path_count++];
  path->header = (const struct xnix_header *)image;
  path->base = (uintptr_t)image;
  sha256(image, size, path->hash);
}

/* Measure one image of the closure and copy the image to its own pages. */
static enum store_error load_image(const uint8_t *file, unsigned long size) {
  const struct xnix_header *header = (const struct xnix_header *)file;
  if (!header_is_sane(header, size) || header->kind != XNIX_KIND_STORE_PATH) {
    console_str("xnix: REFUSED: image ");
    console_dec(path_count);
    console_str(" of the closure is malformed\n");
    return STORE_BAD_IMAGE;
  }
  if (path_count == STORE_MAX_PATHS) {
    console_str("xnix: REFUSED: more store paths than the store table holds\n");
    return STORE_TOO_MANY;
  }

  uintptr_t span = PAGE_ALIGN(header->mem_size);
  if (next_base + span > STORE_END) {
    console_str("xnix: REFUSED: out of memory for store paths\n");
    return STORE_OUT_OF_MEMORY;
  }

  /* The identity is the hash of the bytes as they were built. */
  struct store_path *path = &paths[path_count++];
  sha256(file, size, path->hash);

  /* Copy the file and zero the rest. Nothing else ever writes the read-only part. */
  path->base = next_base;
  path->header = (const struct xnix_header *)path->base;
  memcpy((void *)path->base, file, size);
  memset((void *)(path->base + size), 0, span - size);

  next_base += span + PAGE_SIZE;
  return STORE_OK;
}

/* Point every slot of every store path at the image with the hash the slot names. */
static enum store_error resolve_references(void) {
  for (unsigned i = 0; i < path_count; i++) {
    struct store_path *path = &paths[i];
    const struct xnix_ref *refs =
        (const struct xnix_ref *)((const uint8_t *)path->header + path->header->refs_off);

    for (uint32_t slot = 0; slot < path->header->nrefs; slot++) {
      path->refs[slot] = find_by_hash(refs[slot].hash);
      if (path->refs[slot] != 0) {
        continue;
      }

      console_str("xnix: REFUSED: ");
      console_str(store_name(path));
      console_str("\n      references sha256:");
      console_hash(refs[slot].hash, XNIX_HASH_SIZE);
      console_str("\n      (");
      console_str((const char *)path->header + refs[slot].path_off);
      console_str(")\n      and an image with that hash is not in the closure\n");
      return STORE_MISSING_REFERENCE;
    }
  }
  return STORE_OK;
}

enum store_error store_load_closure(const uint8_t *closure) {
  const struct xnix_closure_header *header = (const struct xnix_closure_header *)closure;
  if (memcmp(header->magic, XNIX_CLOSURE_MAGIC, XNIX_MAGIC_SIZE) != 0 ||
      header->total_size > CLOSURE_MAX_SIZE) {
    console_str("xnix: REFUSED: no closure at ");
    console_addr((uintptr_t)closure);
    console_char('\n');
    return STORE_BAD_CLOSURE;
  }

  /* The images follow the header, each behind its size. */
  unsigned first = path_count;
  unsigned long offset = sizeof *header;
  for (uint32_t i = 0; i < header->count; i++) {
    const struct xnix_closure_entry *entry = (const struct xnix_closure_entry *)(closure + offset);
    offset += sizeof *entry;
    if (offset + entry->size > header->total_size) {
      console_str("xnix: REFUSED: the closure is truncated\n");
      return STORE_BAD_CLOSURE;
    }

    enum store_error error = load_image(closure + offset, entry->size);
    if (error != STORE_OK) {
      return error;
    }
    offset += (entry->size + XNIX_CLOSURE_ALIGN - 1) & ~(unsigned long)(XNIX_CLOSURE_ALIGN - 1);
  }

  if (path_count == first) {
    console_str("xnix: REFUSED: the closure is empty\n");
    return STORE_BAD_CLOSURE;
  }
  root = &paths[first];

  return resolve_references();
}

const struct store_path *store_root(void) { return root; }

unsigned store_count(void) { return path_count; }

const struct store_path *store_at(unsigned index) { return &paths[index]; }

const struct store_path *store_owner(uintptr_t addr) {
  for (unsigned i = 0; i < path_count; i++) {
    if (paths[i].header->kind != XNIX_KIND_STORE_PATH) {
      continue;
    }
    if (addr >= paths[i].base && addr < store_end(&paths[i])) {
      return &paths[i];
    }
  }
  return 0;
}

const char *store_name(const struct store_path *path) {
  return (const char *)path->header + path->header->name_off;
}

const struct xnix_import *store_imports(const struct store_path *path) {
  return (const struct xnix_import *)((const uint8_t *)path->header + path->header->imports_off);
}

const char *store_import_name(const struct store_path *path, const struct xnix_import *import) {
  return (const char *)path->header + import->name_off;
}

uintptr_t store_ro_end(const struct store_path *path) { return path->base + path->header->ro_size; }

uintptr_t store_end(const struct store_path *path) {
  return path->base + PAGE_ALIGN(path->header->mem_size);
}
