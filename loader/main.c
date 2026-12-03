/*
 * storeld-run: minimal freestanding Linux ELF interpreter & loader for
 * store-path-linked binaries (x86_64 and aarch64).
 *
 * Replaces ld.so for immutable Nix store paths. Works in two modes:
 *   1. Native PT_INTERP: Linux maps the executable ELF and invokes storeld-run
 *      with AT_BASE != 0, AT_PHDR, AT_PHNUM, and AT_ENTRY in auxv.
 *   2. Direct CLI: `storeld-run [--verify] [--stats] <root-elf> [args...]`
 *      maps the root ELF itself (AT_BASE == 0).
 *
 * In both modes:
 *   - Reads the .storeld metadata via STORELD_PT_STORELD.
 *   - Walks references breadth-first in /nix/store and maps their PT_LOAD segments.
 *   - Optionally verifies every image's SHA-256 against its parent's pinned digest.
 *   - Writes one 8-byte base address per referenced store path (O(store paths),
 *     not O(symbols)) and immediately mprotects every slot table PROT_READ
 *     before any user instruction executes.
 *   - Calls root->entry(argc, argv).
 */
#include <storeld/image.h>

#include "sha256.h"
#include "sys.h"

#define MAX_IMAGES 256
#define MAX_REFS 64
#define MAX_PHDRS 16

/* Minimal ELF64 definitions (freestanding: no libc headers). */
#define ELF_PT_LOAD 1u
#define ELF_PT_PHDR 6u
#define ELF_PF_X 1u
#define ELF_PF_W 2u
#define ELF_PF_R 4u

#define ELF_AT_NULL 0u
#define ELF_AT_PHDR 3u
#define ELF_AT_PHENT 4u
#define ELF_AT_PHNUM 5u
#define ELF_AT_BASE 7u
#define ELF_AT_ENTRY 9u

#if defined(__x86_64__)
#define STORELD_ELF_MACHINE 62u
#elif defined(__aarch64__)
#define STORELD_ELF_MACHINE 183u
#endif

struct elf64_ehdr {
  uint8_t e_ident[16];
  uint16_t e_type;
  uint16_t e_machine;
  uint32_t e_version;
  uint64_t e_entry;
  uint64_t e_phoff;
  uint64_t e_shoff;
  uint32_t e_flags;
  uint16_t e_ehsize;
  uint16_t e_phentsize;
  uint16_t e_phnum;
  uint16_t e_shentsize;
  uint16_t e_shnum;
  uint16_t e_shstrndx;
};

struct elf64_phdr {
  uint32_t p_type;
  uint32_t p_flags;
  uint64_t p_offset;
  uint64_t p_vaddr;
  uint64_t p_paddr;
  uint64_t p_filesz;
  uint64_t p_memsz;
  uint64_t p_align;
};

struct elf64_auxv {
  uint64_t a_type;
  uint64_t a_val;
};

struct loaded_image {
  const char *path;
  uint8_t *base;
  const struct storeld_header *hdr;
  struct loaded_image *refs[MAX_REFS];
  uint8_t hash[STORELD_HASH_SIZE];
  int hashed;
};

static struct loaded_image images[MAX_IMAGES];
static unsigned image_count;

/* Freestanding string/memory helpers (no libc dependency). */
static size_t cstrlen(const char *s) {
  size_t n = 0;
  while (s[n] != '\0') {
    n++;
  }
  return n;
}

static int cstreq(const char *a, const char *b) {
  while (*a != '\0' && *a == *b) {
    a++;
    b++;
  }
  return *a == *b;
}

static int cmemeq(const void *a, const void *b, size_t n) {
  const uint8_t *pa = (const uint8_t *)a;
  const uint8_t *pb = (const uint8_t *)b;
  for (size_t i = 0; i < n; i++) {
    if (pa[i] != pb[i]) {
      return 0;
    }
  }
  return 1;
}

static void zero_bytes(uint8_t *p, size_t n) {
  for (size_t i = 0; i < n; i++) {
    p[i] = 0;
  }
}

static uint64_t align_up(uint64_t v, uint64_t a) { return (v + a - 1u) & ~(a - 1u); }

static uint64_t align_down(uint64_t v, uint64_t a) { return v & ~(a - 1u); }

static void err_str(const char *s) { sys_write(2, s, cstrlen(s)); }

static void err_u64(uint64_t v) {
  char buf[24];
  size_t i = 0;
  if (v == 0) {
    buf[i++] = '0';
  } else {
    while (v > 0) {
      buf[i++] = (char)('0' + (v % 10));
      v /= 10;
    }
    for (size_t j = 0; j < i / 2; j++) {
      char tmp = buf[j];
      buf[j] = buf[i - 1 - j];
      buf[i - 1 - j] = tmp;
    }
  }
  sys_write(2, buf, i);
}

static void err_hex(const uint8_t *bytes, size_t n) {
  static const char HEX[] = "0123456789abcdef";
  char buf[64];
  size_t pos = 0;
  for (size_t i = 0; i < n; i++) {
    buf[pos++] = HEX[bytes[i] >> 4];
    buf[pos++] = HEX[bytes[i] & 0xf];
    if (pos == sizeof buf) {
      sys_write(2, buf, pos);
      pos = 0;
    }
  }
  if (pos > 0) {
    sys_write(2, buf, pos);
  }
}

__attribute__((noreturn)) static void die(const char *msg) {
  err_str("storeld-run: ");
  err_str(msg);
  err_str("\n");
  sys_exit(127);
}

static int table_fits(uint32_t off, uint32_t count, size_t elem, uint64_t limit) {
  if ((uint64_t)off > limit) {
    return 0;
  }
  return (uint64_t)count <= (limit - (uint64_t)off) / elem;
}

static int string_fits(const uint8_t *hdr_bytes, uint32_t off, uint64_t limit) {
  if ((uint64_t)off >= limit) {
    return 0;
  }
  for (uint64_t i = off; i < limit; i++) {
    if (hdr_bytes[i] == '\0') {
      return 1;
    }
  }
  return 0;
}

static int validate_header(const struct storeld_header *hdr, uint64_t section_size) {
  const uint8_t *hb = (const uint8_t *)hdr;
  if (section_size < sizeof *hdr) {
    return 0;
  }
  if (!cmemeq(hdr->magic, STORELD_IMAGE_MAGIC, STORELD_MAGIC_SIZE)) {
    return 0;
  }
  if (hdr->arch != STORELD_HOST_ARCH) {
    return 0;
  }
  if ((hdr->relro_size % STORELD_PAGE_SIZE) != 0) {
    return 0;
  }
  if (hdr->relro_size > 0) {
    if (hdr->relro_off == 0) {
      return 0;
    }
    uintptr_t relro_addr = (uintptr_t)(hb + hdr->relro_off);
    if ((relro_addr % STORELD_PAGE_SIZE) != 0) {
      return 0;
    }
  } else if (hdr->relro_off != 0) {
    return 0;
  }
  if ((hdr->relr_size % sizeof(uint64_t)) != 0) {
    return 0;
  }
  if (hdr->relr_size > 0 && hdr->relr_off == 0) {
    return 0;
  }
  if (hdr->nrefs > MAX_REFS) {
    return 0;
  }
  if (hdr->nrefs > 0) {
    uint64_t slots_bytes = (uint64_t)hdr->nrefs * sizeof(uint64_t);
    if (hdr->slots_off == 0 || hdr->relro_size == 0 || hdr->slots_off < hdr->relro_off ||
        (uint64_t)(hdr->slots_off - hdr->relro_off) + slots_bytes > hdr->relro_size) {
      return 0;
    }
  } else if (hdr->slots_off != 0) {
    return 0;
  }

  if (!table_fits(hdr->refs_off, hdr->nrefs, sizeof(struct storeld_ref), section_size)) {
    return 0;
  }
  if (!table_fits(hdr->imports_off, hdr->nimports, sizeof(struct storeld_import), section_size)) {
    return 0;
  }
  if (!table_fits(hdr->exports_off, hdr->nexports, sizeof(struct storeld_export), section_size)) {
    return 0;
  }
  if (!string_fits(hb, hdr->name_off, section_size)) {
    return 0;
  }

  const struct storeld_ref *refs = (const struct storeld_ref *)(hb + hdr->refs_off);
  for (uint32_t i = 0; i < hdr->nrefs; i++) {
    if (!string_fits(hb, refs[i].path_off, section_size)) {
      return 0;
    }
  }
  return 1;
}

/* Apply standard ELF DT_RELR packed intra-image relative relocations (`+= base`). */
static uint64_t apply_relr(uint8_t *base, const uint64_t *relr, size_t relr_size) {
  uint64_t *where = NULL;
  uint64_t base_val = (uint64_t)(uintptr_t)base;
  uint64_t applied = 0;
  size_t count = relr_size / sizeof(uint64_t);

  for (size_t i = 0; i < count; i++) {
    uint64_t entry = relr[i];
    if ((entry & 1u) == 0) {
      where = (uint64_t *)(base + entry);
      *where++ += base_val;
      applied++;
    } else {
      if (where == NULL) {
        die("malformed .relr.dyn bitmap without base address");
      }
      uint64_t bits = entry >> 1;
      for (unsigned bit = 0; bits != 0; bit++, bits >>= 1) {
        if (bits & 1u) {
          where[bit] += base_val;
          applied++;
        }
      }
      where += 63;
    }
  }
  return applied;
}

static struct loaded_image *find_loaded(const char *path) {
  for (unsigned i = 0; i < image_count; i++) {
    if (cstreq(images[i].path, path)) {
      return &images[i];
    }
  }
  return NULL;
}

static int elf_prot(uint32_t flags) {
  int prot = 0;
  if (flags & ELF_PF_R) {
    prot |= PROT_READ;
  }
  if (flags & ELF_PF_W) {
    prot |= PROT_WRITE;
  }
  if (flags & ELF_PF_X) {
    prot |= PROT_EXEC;
  }
  return prot;
}

static struct loaded_image *load_one(const char *path, const uint8_t *expected_hash, int verify) {
  struct loaded_image *existing = find_loaded(path);
  if (existing != NULL) {
    if (verify && expected_hash != NULL &&
        !cmemeq(existing->hash, expected_hash, STORELD_HASH_SIZE)) {
      err_str("storeld-run: REFUSED: hash mismatch for ");
      err_str(path);
      err_str("\n");
      sys_exit(126);
    }
    return existing;
  }

  if (image_count == MAX_IMAGES) {
    die("too many store paths in closure");
  }

  long fd = sys_open_ro(path);
  if (fd < 0) {
    err_str("storeld-run: cannot open ");
    err_str(path);
    err_str("\n");
    sys_exit(127);
  }

  long fsize_raw = sys_lseek((int)fd, 0, SEEK_END);
  if (fsize_raw < (long)sizeof(struct elf64_ehdr)) {
    sys_close((int)fd);
    die("ELF file is too small");
  }
  uint64_t fsize = (uint64_t)fsize_raw;

  /* Map ELF headers (or full file when --verify needs SHA-256). */
  size_t probe_len = verify ? (size_t)fsize : STORELD_PAGE_SIZE;
  if (probe_len > (size_t)fsize) {
    probe_len = (size_t)fsize;
  }
  uint8_t *probe = (uint8_t *)sys_mmap(NULL, probe_len, PROT_READ, MAP_PRIVATE, (int)fd, 0);
  if (sys_mmap_failed(probe)) {
    sys_close((int)fd);
    die("mmap ELF header probe failed");
  }

  const struct elf64_ehdr *eh = (const struct elf64_ehdr *)probe;
  if (eh->e_ident[0] != 0x7f || eh->e_ident[1] != 'E' || eh->e_ident[2] != 'L' ||
      eh->e_ident[3] != 'F' || eh->e_ident[4] != 2 || eh->e_ident[5] != 1 ||
      eh->e_machine != STORELD_ELF_MACHINE || eh->e_phnum == 0 || eh->e_phnum > MAX_PHDRS ||
      eh->e_phentsize < sizeof(struct elf64_phdr) ||
      eh->e_phoff + (uint64_t)eh->e_phnum * eh->e_phentsize > probe_len) {
    sys_munmap(probe, probe_len);
    sys_close((int)fd);
    err_str("storeld-run: invalid or wrong-architecture ELF: ");
    err_str(path);
    err_str("\n");
    sys_exit(126);
  }

  uint8_t digest[STORELD_HASH_SIZE];
  if (verify) {
    storeld_sha256(probe, (size_t)fsize, digest);
    if (expected_hash != NULL && !cmemeq(digest, expected_hash, STORELD_HASH_SIZE)) {
      err_str("storeld-run: REFUSED: ");
      err_str(path);
      err_str("\n  expected sha256:");
      err_hex(expected_hash, STORELD_HASH_SIZE);
      err_str("\n  actual   sha256:");
      err_hex(digest, STORELD_HASH_SIZE);
      err_str("\n");
      sys_exit(126);
    }
  }

  struct elf64_phdr phdrs[MAX_PHDRS];
  uint16_t phnum = eh->e_phnum;
  uint64_t max_end = 0;
  int storeld_idx = -1;
  for (uint16_t i = 0; i < phnum; i++) {
    const struct elf64_phdr *ph =
        (const struct elf64_phdr *)(probe + eh->e_phoff + (uint64_t)i * eh->e_phentsize);
    phdrs[i] = *ph;
    if (ph->p_type == ELF_PT_LOAD && ph->p_memsz > 0) {
      uint64_t end = align_up(ph->p_vaddr + ph->p_memsz, STORELD_PAGE_SIZE);
      if (end > max_end) {
        max_end = end;
      }
    } else if (ph->p_type == STORELD_PT_STORELD) {
      storeld_idx = (int)i;
    }
  }
  sys_munmap(probe, probe_len);

  if (max_end == 0 || storeld_idx < 0) {
    sys_close((int)fd);
    err_str("storeld-run: ELF missing PT_LOAD or PT_STORELD: ");
    err_str(path);
    err_str("\n");
    sys_exit(126);
  }

  /* Reserve one contiguous ASLR virtual address span for [0, max_end). */
  uint8_t *base =
      (uint8_t *)sys_mmap(NULL, (size_t)max_end, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (sys_mmap_failed(base)) {
    sys_close((int)fd);
    die("mmap reserve failed");
  }

  /* Map each PT_LOAD segment directly from the immutable ELF file (or anonymous for slots/bss). */
  for (uint16_t i = 0; i < phnum; i++) {
    const struct elf64_phdr *ph = &phdrs[i];
    if (ph->p_type != ELF_PT_LOAD || ph->p_memsz == 0) {
      continue;
    }
    uint64_t seg_start = align_down(ph->p_vaddr, STORELD_PAGE_SIZE);
    uint64_t page_off = ph->p_vaddr - seg_start;
    int prot = elf_prot(ph->p_flags);

    if (ph->p_filesz > 0) {
      if (ph->p_offset < page_off || ph->p_offset + ph->p_filesz > fsize) {
        sys_close((int)fd);
        die("PT_LOAD file range out of bounds");
      }
      uint64_t file_off = ph->p_offset - page_off;
      uint64_t map_len = align_up(page_off + ph->p_filesz, STORELD_PAGE_SIZE);
      void *seg = sys_mmap(base + seg_start, (size_t)map_len, prot, MAP_PRIVATE | MAP_FIXED,
                           (int)fd, (long)file_off);
      if (sys_mmap_failed(seg)) {
        sys_close((int)fd);
        die("mmap PT_LOAD segment failed");
      }
      if ((ph->p_flags & ELF_PF_W) && ph->p_memsz > ph->p_filesz) {
        uint64_t tail_start = ph->p_vaddr + ph->p_filesz;
        uint64_t tail_end = seg_start + map_len;
        if (tail_end > tail_start) {
          zero_bytes(base + tail_start, (size_t)(tail_end - tail_start));
        }
        uint64_t mem_end = align_up(ph->p_vaddr + ph->p_memsz, STORELD_PAGE_SIZE);
        if (mem_end > tail_end) {
          void *bss = sys_mmap(base + tail_end, (size_t)(mem_end - tail_end), prot,
                               MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
          if (sys_mmap_failed(bss)) {
            sys_close((int)fd);
            die("mmap .bss failed");
          }
        }
      }
    } else {
      uint64_t map_len = align_up(page_off + ph->p_memsz, STORELD_PAGE_SIZE);
      void *anon = sys_mmap(base + seg_start, (size_t)map_len, prot,
                            MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
      if (sys_mmap_failed(anon)) {
        sys_close((int)fd);
        die("mmap anonymous PT_LOAD segment failed");
      }
    }
  }
  sys_close((int)fd);

  const struct storeld_header *hdr =
      (const struct storeld_header *)(base + phdrs[storeld_idx].p_vaddr);
  if (!validate_header(hdr, phdrs[storeld_idx].p_filesz)) {
    err_str("storeld-run: invalid .storeld header: ");
    err_str(path);
    err_str("\n");
    sys_exit(126);
  }

  struct loaded_image *img = &images[image_count++];
  img->path = path;
  img->base = base;
  img->hdr = hdr;
  img->hashed = verify;
  if (verify) {
    for (int i = 0; i < STORELD_HASH_SIZE; i++) {
      img->hash[i] = digest[i];
    }
  }
  return img;
}

static struct loaded_image *attach_kernel_root(uint64_t at_phdr, uint64_t at_phent,
                                               uint64_t at_phnum) {
  if (at_phdr == 0 || at_phent < sizeof(struct elf64_phdr) || at_phnum == 0 ||
      at_phnum > MAX_PHDRS) {
    die("invalid auxv program headers");
  }

  uint64_t phdr_vaddr = 0;
  int has_phdr = 0;
  const struct elf64_phdr *storeld_ph = NULL;

  for (uint64_t i = 0; i < at_phnum; i++) {
    const struct elf64_phdr *ph = (const struct elf64_phdr *)(uintptr_t)(at_phdr + i * at_phent);
    if (ph->p_type == ELF_PT_PHDR) {
      phdr_vaddr = ph->p_vaddr;
      has_phdr = 1;
    } else if (ph->p_type == STORELD_PT_STORELD) {
      storeld_ph = ph;
    }
  }

  if (!has_phdr || storeld_ph == NULL) {
    die("kernel-mapped executable missing PT_PHDR or PT_STORELD");
  }

  uint8_t *base = (uint8_t *)(uintptr_t)(at_phdr - phdr_vaddr);
  const struct storeld_header *hdr = (const struct storeld_header *)(base + storeld_ph->p_vaddr);
  if (!validate_header(hdr, storeld_ph->p_filesz)) {
    die("invalid .storeld header in executable");
  }

  struct loaded_image *root = &images[image_count++];
  root->path = (const char *)((const uint8_t *)hdr + hdr->name_off);
  root->base = base;
  root->hdr = hdr;
  root->hashed = 0;
  return root;
}

static uint64_t now_ns(void) {
  struct storeld_timespec ts;
  sys_clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

int storeld_loader_main(uint64_t *sp) {
  int argc = (int)sp[0];
  char **argv = (char **)&sp[1];

  /* Walk past argv[0..argc-1], NULL, and envp[] to reach auxv[]. */
  char **envp = argv + argc + 1;
  int verify = 0;
  int stats = 0;
  char **ep = envp;
  while (*ep != NULL) {
    if (cstreq(*ep, "STORELD_VERIFY=1")) {
      verify = 1;
    } else if (cstreq(*ep, "STORELD_STATS=1")) {
      stats = 1;
    }
    ep++;
  }

  const struct elf64_auxv *auxv = (const struct elf64_auxv *)(ep + 1);
  uint64_t at_phdr = 0;
  uint64_t at_phent = 0;
  uint64_t at_phnum = 0;
  uint64_t at_base = 0;
  uint64_t at_entry = 0;
  for (; auxv->a_type != ELF_AT_NULL; auxv++) {
    if (auxv->a_type == ELF_AT_PHDR) {
      at_phdr = auxv->a_val;
    } else if (auxv->a_type == ELF_AT_PHENT) {
      at_phent = auxv->a_val;
    } else if (auxv->a_type == ELF_AT_PHNUM) {
      at_phnum = auxv->a_val;
    } else if (auxv->a_type == ELF_AT_BASE) {
      at_base = auxv->a_val;
    } else if (auxv->a_type == ELF_AT_ENTRY) {
      at_entry = auxv->a_val;
    }
  }

  uint64_t t0 = 0;
  struct loaded_image *root = NULL;
  int app_argc = argc;
  char **app_argv = argv;

  if (at_base != 0) {
    /* Invoked natively by Linux as PT_INTERP: root ELF is already mapped. */
    t0 = stats ? now_ns() : 0;
    root = attach_kernel_root(at_phdr, at_phent, at_phnum);
  } else {
    /* Invoked directly from CLI: parse flags and map root ELF. */
    int argi = 1;
    while (argi < argc) {
      if (cstreq(argv[argi], "--verify")) {
        verify = 1;
        argi++;
      } else if (cstreq(argv[argi], "--stats")) {
        stats = 1;
        argi++;
      } else if (cstreq(argv[argi], "--")) {
        argi++;
        break;
      } else {
        break;
      }
    }

    if (argi >= argc) {
      err_str("usage: storeld-run [--verify] [--stats] <root-elf> [args...]\n");
      return 2;
    }

    t0 = stats ? now_ns() : 0;
    root = load_one(argv[argi], NULL, verify);
    app_argc = argc - argi;
    app_argv = argv + argi;
  }

  /* BFS load every direct and transitive reference in /nix/store. */
  for (unsigned i = 0; i < image_count; i++) {
    struct loaded_image *img = &images[i];
    const uint8_t *hb = (const uint8_t *)img->hdr;
    const struct storeld_ref *refs = (const struct storeld_ref *)(hb + img->hdr->refs_off);
    for (uint32_t s = 0; s < img->hdr->nrefs; s++) {
      const char *ref_path = (const char *)(hb + refs[s].path_off);
      img->refs[s] = load_one(ref_path, refs[s].hash, verify);
    }
  }

  /*
   * Apply any packed intra-image RELR relative relocations, write one base
   * address per direct reference (O(store paths)), and lock the entire RELRO
   * region (.data.rel.ro + .storeld.slots) PROT_READ before main() runs.
   */
  uint64_t total_imports = 0;
  uint64_t total_slot_writes = 0;
  uint64_t total_relro_pages = 0;
  uint64_t total_relr = 0;
  for (unsigned i = 0; i < image_count; i++) {
    struct loaded_image *img = &images[i];
    total_imports += img->hdr->nimports;
    if (img->hdr->relr_size > 0) {
      const uint64_t *relr = (const uint64_t *)((uintptr_t)img->hdr + img->hdr->relr_off);
      total_relr += apply_relr(img->base, relr, img->hdr->relr_size);
    }
    if (img->hdr->nrefs > 0) {
      uint64_t *slots = (uint64_t *)((uintptr_t)img->hdr + img->hdr->slots_off);
      for (uint32_t s = 0; s < img->hdr->nrefs; s++) {
        slots[s] = (uint64_t)(uintptr_t)img->refs[s]->base;
      }
      total_slot_writes += img->hdr->nrefs;
    }
    if (img->hdr->relro_size > 0) {
      void *relro = (void *)((uintptr_t)img->hdr + img->hdr->relro_off);
      if (sys_mprotect(relro, img->hdr->relro_size, PROT_READ) != 0) {
        die("mprotect RELRO/slot table PROT_READ failed");
      }
      total_relro_pages += img->hdr->relro_size / STORELD_PAGE_SIZE;
    }
  }

  if (stats) {
    uint64_t dt_us = (now_ns() - t0) / 1000ull;
    err_str("storeld-run: loaded ");
    err_u64(image_count);
    err_str(" store paths, ");
    err_u64(total_imports);
    err_str(" imports bound via ");
    err_u64(total_slot_writes);
    err_str(" slot writes");
    if (total_relr > 0) {
      err_str(" + ");
      err_u64(total_relr);
      err_str(" RELR");
    }
    err_str(" (");
    err_u64(total_relro_pages);
    err_str(" RO slot pages) in ");
    err_u64(dt_us);
    err_str(" us\n");
    if (verify && root->hashed) {
      err_str("storeld-run: root sha256:");
      err_hex(root->hash, STORELD_HASH_SIZE);
      err_str("\n");
    }
  }

  if (root->hdr->entry == 0) {
    die("root image has no entry point");
  }

  typedef int (*entry_fn)(int, char **);
  uintptr_t entry_addr =
      at_base != 0 ? (uintptr_t)at_entry : ((uintptr_t)root->hdr + root->hdr->entry);
  entry_fn entry = (entry_fn)entry_addr;
  return entry(app_argc, app_argv);
}
