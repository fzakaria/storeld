/*
 * storeld-run: minimal freestanding Linux userspace loader for storeld store-path images.
 *
 * Replaces ld.so for immutable Nix store paths on x86_64 and aarch64 Linux:
 *   1. Opens the root .sld image and walks its references directly in /nix/store.
 *   2. mmaps each image's R-X segment directly from disk (shared across processes),
 *      maps a 1-page slot base table (only if nrefs > 0), and maps .data/.bss.
 *   3. Optionally SHA-256 verifies every image against its parent's pinned hash.
 *   4. Writes one 8-byte base address per referenced store path (O(store paths),
 *      not O(symbols)) and immediately mprotects every slot table PROT_READ
 *      before any user instruction executes.
 *   5. Calls root->entry(argc, argv).
 */
#include <storeld/image.h>

#include "sha256.h"
#include "sys.h"

#define MAX_IMAGES 256
#define MAX_REFS 64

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

static int table_fits(uint32_t off, uint32_t count, size_t elem, uint32_t limit) {
  if (off > limit) {
    return 0;
  }
  return count <= (limit - off) / elem;
}

static int string_fits(const uint8_t *base, uint32_t off, uint32_t limit) {
  if (off >= limit) {
    return 0;
  }
  for (uint32_t i = off; i < limit; i++) {
    if (base[i] == '\0') {
      return 1;
    }
  }
  return 0;
}

static int validate_header(const uint8_t *base, const struct storeld_header *hdr, uint64_t fsize) {
  if (fsize < sizeof *hdr) {
    return 0;
  }
  if (!cmemeq(hdr->magic, STORELD_IMAGE_MAGIC, STORELD_MAGIC_SIZE)) {
    return 0;
  }
  if (hdr->arch != STORELD_HOST_ARCH) {
    return 0;
  }
  if (hdr->file_size != fsize || hdr->mem_size < hdr->file_size) {
    return 0;
  }
  if (hdr->ro_size == 0 || (hdr->ro_size % STORELD_PAGE_SIZE) != 0) {
    return 0;
  }
  if ((hdr->slots_size % STORELD_PAGE_SIZE) != 0 || (hdr->rw_off % STORELD_PAGE_SIZE) != 0) {
    return 0;
  }
  if (hdr->ro_size + hdr->slots_size != hdr->rw_off) {
    return 0;
  }
  if (hdr->nrefs > MAX_REFS) {
    return 0;
  }
  if (hdr->nrefs > 0) {
    if (hdr->slots_off != hdr->ro_size || hdr->slots_size < hdr->nrefs * sizeof(uint64_t)) {
      return 0;
    }
  } else {
    if (hdr->slots_off != 0 || hdr->slots_size != 0) {
      return 0;
    }
  }
  if (hdr->ro_size > hdr->file_size || hdr->rw_off > hdr->mem_size) {
    return 0;
  }

  uint32_t lim = hdr->ro_size;
  if (!table_fits(hdr->refs_off, hdr->nrefs, sizeof(struct storeld_ref), lim)) {
    return 0;
  }
  if (!table_fits(hdr->imports_off, hdr->nimports, sizeof(struct storeld_import), lim)) {
    return 0;
  }
  if (!table_fits(hdr->exports_off, hdr->nexports, sizeof(struct storeld_export), lim)) {
    return 0;
  }
  if (!string_fits(base, hdr->name_off, lim)) {
    return 0;
  }
  if (hdr->entry >= lim) {
    return 0;
  }

  const struct storeld_ref *refs = (const struct storeld_ref *)(base + hdr->refs_off);
  for (uint32_t i = 0; i < hdr->nrefs; i++) {
    if (!string_fits(base, refs[i].path_off, lim)) {
      return 0;
    }
  }
  return 1;
}

static struct loaded_image *find_loaded(const char *path) {
  for (unsigned i = 0; i < image_count; i++) {
    if (cstreq(images[i].path, path)) {
      return &images[i];
    }
  }
  return NULL;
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
  if (fsize_raw < (long)sizeof(struct storeld_header)) {
    sys_close((int)fd);
    die("image file is too small");
  }
  uint64_t fsize = (uint64_t)fsize_raw;

  /* Map up to two pages to inspect the header (page 0 may hold a #! shebang). */
  size_t probe_len = verify ? (size_t)fsize : (2u * STORELD_PAGE_SIZE);
  if (probe_len > (size_t)fsize) {
    probe_len = (size_t)fsize;
  }
  uint8_t *probe = (uint8_t *)sys_mmap(NULL, probe_len, PROT_READ, MAP_PRIVATE, (int)fd, 0);
  if (sys_mmap_failed(probe)) {
    sys_close((int)fd);
    die("mmap header probe failed");
  }

  /* Executable .sld binaries may prepend a 4096-byte #!/.../storeld-run page. */
  uint64_t img_off = 0;
  if (probe_len >= STORELD_PAGE_SIZE + sizeof(struct storeld_header) && probe[0] == '#' &&
      probe[1] == '!') {
    img_off = STORELD_PAGE_SIZE;
  }
  uint64_t img_size = fsize - img_off;

  struct storeld_header hdr_copy = *(const struct storeld_header *)(probe + img_off);
  if (!cmemeq(hdr_copy.magic, STORELD_IMAGE_MAGIC, STORELD_MAGIC_SIZE) ||
      hdr_copy.arch != STORELD_HOST_ARCH || hdr_copy.ro_size == 0 ||
      hdr_copy.mem_size < hdr_copy.ro_size || (hdr_copy.ro_size % STORELD_PAGE_SIZE) != 0) {
    sys_munmap(probe, probe_len);
    sys_close((int)fd);
    err_str("storeld-run: invalid or wrong-architecture image: ");
    err_str(path);
    err_str("\n");
    sys_exit(126);
  }
  uint8_t digest[STORELD_HASH_SIZE];
  if (verify) {
    storeld_sha256(probe + img_off, (size_t)img_size, digest);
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
  sys_munmap(probe, probe_len);

  /* Reserve one contiguous ASLR virtual address span for [0, mem_size). */
  uint8_t *base =
      (uint8_t *)sys_mmap(NULL, hdr_copy.mem_size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (sys_mmap_failed(base)) {
    sys_close((int)fd);
    die("mmap reserve failed");
  }

  /* 1. R-X segment: mapped directly from the immutable file (shared across processes). */
  void *rx = sys_mmap(base, hdr_copy.ro_size, PROT_READ | PROT_EXEC, MAP_PRIVATE | MAP_FIXED,
                      (int)fd, (long)img_off);
  if (sys_mmap_failed(rx)) {
    sys_close((int)fd);
    die("mmap R-X segment failed");
  }

  /* Validate the full header now that the whole R-X region is mapped. */
  const struct storeld_header *hdr = (const struct storeld_header *)base;
  if (!validate_header(base, hdr, img_size)) {
    sys_close((int)fd);
    err_str("storeld-run: invalid or incompatible image header: ");
    err_str(path);
    err_str("\n");
    sys_exit(126);
  }

  /* 2. Slot base table: 1 anonymous page, populated below and immediately mprotect'd R--. */
  if (hdr->slots_size > 0) {
    void *sl = sys_mmap(base + hdr->slots_off, hdr->slots_size, PROT_READ | PROT_WRITE,
                        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (sys_mmap_failed(sl)) {
      sys_close((int)fd);
      die("mmap slot table failed");
    }
  }

  /* 3. Writable .data and .bss, if present. */
  if (hdr->mem_size > hdr->rw_off) {
    uint32_t data_pages = 0;
    if (hdr->file_size > hdr->rw_off) {
      uint32_t data_len = hdr->file_size - hdr->rw_off;
      data_pages = (data_len + STORELD_PAGE_SIZE - 1u) & ~(STORELD_PAGE_SIZE - 1u);
      void *rw = sys_mmap(base + hdr->rw_off, data_pages, PROT_READ | PROT_WRITE,
                          MAP_PRIVATE | MAP_FIXED, (int)fd, (long)(img_off + hdr->rw_off));
      if (sys_mmap_failed(rw)) {
        sys_close((int)fd);
        die("mmap .data failed");
      }
      if (data_pages > data_len) {
        zero_bytes(base + hdr->file_size, data_pages - data_len);
      }
    }
    uint32_t bss_off = hdr->rw_off + data_pages;
    if (hdr->mem_size > bss_off) {
      void *bss = sys_mmap(base + bss_off, hdr->mem_size - bss_off, PROT_READ | PROT_WRITE,
                           MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
      if (sys_mmap_failed(bss)) {
        sys_close((int)fd);
        die("mmap .bss failed");
      }
    }
  }

  sys_close((int)fd);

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

static uint64_t now_ns(void) {
  struct storeld_timespec ts;
  sys_clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

int storeld_loader_main(int argc, char **argv) {
  int verify = 0;
  int stats = 0;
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
    err_str("usage: storeld-run [--verify] [--stats] <root.sld> [args...]\n");
    return 2;
  }

  uint64_t t0 = stats ? now_ns() : 0;

  /* BFS load the root store path and every direct/transitive reference. */
  struct loaded_image *root = load_one(argv[argi], NULL, verify);
  for (unsigned i = 0; i < image_count; i++) {
    struct loaded_image *img = &images[i];
    const struct storeld_ref *refs = (const struct storeld_ref *)(img->base + img->hdr->refs_off);
    for (uint32_t s = 0; s < img->hdr->nrefs; s++) {
      const char *ref_path = (const char *)(img->base + refs[s].path_off);
      img->refs[s] = load_one(ref_path, refs[s].hash, verify);
    }
  }

  /*
   * O(store paths) binding: write one base address per direct reference and
   * lock the slot table read-only before any user instruction executes.
   */
  uint64_t total_imports = 0;
  uint64_t total_slot_writes = 0;
  uint64_t total_slot_pages = 0;
  for (unsigned i = 0; i < image_count; i++) {
    struct loaded_image *img = &images[i];
    total_imports += img->hdr->nimports;
    if (img->hdr->nrefs == 0) {
      continue;
    }
    uint64_t *slots = (uint64_t *)(img->base + img->hdr->slots_off);
    for (uint32_t s = 0; s < img->hdr->nrefs; s++) {
      slots[s] = (uint64_t)(uintptr_t)img->refs[s]->base;
    }
    if (sys_mprotect(slots, img->hdr->slots_size, PROT_READ) != 0) {
      die("mprotect slot table PROT_READ failed");
    }
    total_slot_writes += img->hdr->nrefs;
    total_slot_pages += img->hdr->slots_size / STORELD_PAGE_SIZE;
  }

  if (stats) {
    uint64_t dt_us = (now_ns() - t0) / 1000ull;
    err_str("storeld-run: loaded ");
    err_u64(image_count);
    err_str(" store paths, ");
    err_u64(total_imports);
    err_str(" imports bound via ");
    err_u64(total_slot_writes);
    err_str(" slot writes (");
    err_u64(total_slot_pages);
    err_str(" RO slot pages) in ");
    err_u64(dt_us);
    err_str(" us\n");
    if (verify) {
      err_str("storeld-run: root sha256:");
      err_hex(root->hash, STORELD_HASH_SIZE);
      err_str("\n");
    }
  }

  if (root->hdr->entry == 0) {
    die("root image has no entry point");
  }

  typedef int (*entry_fn)(int, char **);
  entry_fn entry = (entry_fn)(uintptr_t)(root->base + root->hdr->entry);
  return entry(argc - argi, argv + argi);
}
