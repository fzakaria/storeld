# storeld Specification

storeld is a store-path binary format, linker (`storeld`), and freestanding Linux
loader (`storeld-run`) for `x86_64` and `aarch64`. It makes an immutable Nix store
path—rather than an individual symbol—the unit of dynamic linkage, reducing
load-time work from $O(\text{imported symbols})$ to $O(\text{referenced store paths})$.

This document specifies the binary format, the stub ABI, and the loader
semantics. [design.md](design.md) explains the motivation, measurements,
tradeoffs, and future hardware outlook.

## Terms

Store path
: An immutable output directory under `/nix/store`. An storeld derivation places
one flat image file in its `out` output (`lib/<name>.sld`), so
`nix-store --query --references` reports the exact dependency graph stored in
the image header.

Image
: One store path compiled to a page-aligned, position-independent flat memory
image (`STORELD1`), defined in [include/storeld/image.h](../include/storeld/image.h).

Identity
: The SHA-256 digest of an image's file bytes `[0, file_size)`.

Reference (slot)
: A pair `(sha256, path)` naming a referenced `.sld` image in `/nix/store`.
References are numbered from `0`; the index is the reference's _slot_.

Import
: A build-time resolved callee `(slot, offset, name_off)`. Both `slot` and
`offset` are constants fixed when the importing store path is built.

Export
: A pair `(offset, name_off)` recording the byte offset of a function offered
to downstream store paths at build time.

## Image layout

Every image is linked at virtual address `0`, so every symbol value equals its
byte offset from the image's runtime base address. All segment boundaries are
aligned to `STORELD_PAGE_SIZE` (`4096` bytes):

| Virtual range                         | Permissions           | Backing                      | Contents                                                                       |
| ------------------------------------- | --------------------- | ---------------------------- | ------------------------------------------------------------------------------ |
| `[0, ro_size)`                        | `PROT_READ \| EXEC`   | File (`[0, ro_size)`)        | Header, `refs[]`, `imports[]`, `exports[]`, strings, stubs, `.text`, `.rodata` |
| `[slots_off, slots_off + slots_size)` | `RW` then `PROT_READ` | Anonymous (when `nrefs > 0`) | `uint64_t __storeld_slot_bases[nrefs]` (absent when `nrefs == 0`)              |
| `[rw_off, file_size)`                 | `PROT_READ \| WRITE`  | File (`[rw_off, file_size)`) | Initialized `.data` (absent when `.data` is empty)                             |
| `[ALIGN(file_size), mem_size)`        | `PROT_READ \| WRITE`  | Anonymous                    | Zero-initialized `.bss`                                                        |

Key invariants enforced by `storeld seal` and `storeld-run`:

- `magic == "STORELD1"`, `arch` matches host (`1` = `x86_64`, `2` = `aarch64`).
- `ro_size > 0` and `ro_size % 4096 == 0`, `slots_size % 4096 == 0`,
  `rw_off % 4096 == 0`, and `ro_size + slots_size == rw_off`.
- If `nrefs > 0`: `slots_off == ro_size` and `slots_size >= nrefs * 8`.
  If `nrefs == 0`: `slots_off == 0` and `slots_size == 0` (zero linkage pages).
- `ro_size <= file_size <= mem_size`. When `.data` is empty, `file_size == ro_size`
  so the file on disk does not store zero padding for `.storeld.slots`.
- Every table (`refs`, `imports`, `exports`) and every NUL-terminated string
  (`name_off`, `refs[i].path_off`) lies strictly inside `[0, ro_size)`.

## Stock-ISA import stubs

Unmodified C/C++ code calls imported functions normally (`call foo` / `bl foo`).
`storeld glue` defines a local function symbol for each import in
`.text.storeld.imports` that computes `base = __storeld_slot_bases[slot] + offset`
and tail-jumps without touching the stack, argument registers, or return address.

### `x86_64` (System V AMD64 ABI)

Uses `r11` (caller-saved scratch register, unused for arguments or return values):

```asm
foo:
    movq  __storeld_slot_bases + slot*8(%rip), %r11
    addq  $offset, %r11          # omitted if offset == 0
    jmpq  *%r11
```

Size: 17 bytes (aligned to 16 bytes), 3 instructions, 1 L1-hot load from the
current image's slot base table.

### `aarch64` (AAPCS64)

Uses `x16`/`x17` (IP0/IP1, explicitly reserved by AAPCS64 for inter-procedural
linker veneers):

```asm
foo:
    adrp  x16, __storeld_slot_bases + slot*8
    ldr   x16, [x16, #:lo12:__storeld_slot_bases + slot*8]
    add   x16, x16, #offset      # or movz/movk x17 + add for offset >= 4096
    br    x16
```

Size: 16 bytes (`offset < 4096`), 20 bytes (`offset < 65536`), or 24 bytes
(up to 4 GiB), 1 L1-hot load.

## Relocations

An storeld image is never patched at load time (only the separate `.storeld.slots`
page is populated). Therefore:

- Intra-image code and data references use PC-relative addressing (`-fPIE -fvisibility=hidden`).
- Cross-image function calls bind statically at build time to the local stub in
  `.text.storeld.imports`.
- `storeld check` rejects object files containing load-time absolute relocations
  (`R_X86_64_64`, `R_X86_64_32`, `R_X86_64_32S`, `R_AARCH64_ABS64`,
  `R_AARCH64_ABS32`) in loaded sections.

## Loader semantics (`storeld-run`)

`storeld-run [--verify] [--stats] <root.sld> [args...]` executes a root image:

1. **Closure discovery (BFS).** Opens `root.sld`, maps its header, and walks
   every `refs[s].path` transitively, deduplicating shared store paths (such as
   `libc` in diamond dependency graphs).
2. **Optional cryptographic verification (`--verify`).** Computes SHA-256 over
   each image's file bytes `[0, file_size)` and checks it against the parent's
   `refs[s].hash`. Any mismatch aborts with exit code `126` before user code runs.
3. **Mapping.** For each image, reserves `[0, mem_size)` via anonymous
   `PROT_NONE` `mmap` (preserving full Linux ASLR), maps `[0, ro_size)` as
   `PROT_READ | PROT_EXEC` directly from the immutable file, maps `.storeld.slots`
   (if `nrefs > 0`) as anonymous `PROT_READ | PROT_WRITE`, and maps `.data`/`.bss`
   (if `mem_size > rw_off`).
4. **$O(\text{store paths})$ binding.** For each image with `nrefs > 0`, writes
   `__storeld_slot_bases[s] = refs[s]->base` for `0 <= s < nrefs` and immediately
   calls `mprotect(__storeld_slot_bases, slots_size, PROT_READ)`.
5. **Execution.** Invokes `((int (*)(int, char **))(root->base + root->hdr->entry))(argc, argv)`
   and exits with its return status via `exit_group`.

## Auditing and diffing

- `storeld audit [--json] [--all] <image...>` prints each image's architecture,
  SHA-256, segment layout, import-to-slot compression ratio, references,
  imports, and exports.
- `storeld diff <old.sld> <new.sld>` compares two builds of a store path and
  reports size delta, added/removed/changed references, and added/removed
  imports and exports.
