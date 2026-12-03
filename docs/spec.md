# storeld Specification

storeld is a store-path-linked ELF convention (`.storeld` section + `PT_STORELD`
program header), linker wrapper (`storeld` / `storeld-cc`), and freestanding
Linux ELF interpreter (`storeld-run`) for `x86_64` and `aarch64`. It makes an
immutable Nix store path—rather than an individual symbol—the unit of dynamic
linkage, reducing load-time work from $O(\text{imported symbols})$ to
$O(\text{referenced store paths})$ while keeping every binary a standard Linux
ELF64 PIE/DSO.

This document specifies the ELF layout, the `.storeld` metadata header, the stub
ABI, and the loader semantics. [design.md](design.md) explains the motivation,
measurements, tradeoffs, and future hardware outlook.

## Terms

Store path
: An immutable output directory under `/nix/store`. A storeld derivation places
a library ELF in `lib/<name>.so` or an executable ELF in `bin/<name>` (with
`PT_INTERP = storeld-run`), so `nix-store --query --references` reports the
exact dependency graph embedded in `.storeld` (plus `storeld-run` for
executables).

Image
: One store path compiled to a standard Linux ELF64 `ET_DYN` (PIE/DSO) carrying
a read-only `.storeld` section located by `STORELD_PT_STORELD` (`0x6574534c`),
defined in [include/storeld/image.h](../include/storeld/image.h).

Identity
: The SHA-256 digest of the ELF image's complete file bytes on disk.

Reference (slot)
: A pair `(sha256, path)` naming a referenced `.so` ELF in `/nix/store`.
References are numbered from `0`; the index is the reference's _slot_.

Import
: A build-time resolved callee `(slot, offset, name_off)`. `slot` is the
reference index and `offset` is the callee's ELF virtual address (offset from
the referenced ELF's runtime load base), both fixed at build time.

Export
: A pair `(offset, name_off)` recording the offset of an exported function
relative to `__storeld_header`, read by downstream store paths at build time.

## ELF layout

Every image is linked with `ld.lld -pie --no-dynamic-linker -z max-page-size=4096`
and either `tools/image.ld` (libraries) or `tools/exec.ld` (executables). All
dynamic linker sections (`.dynamic`, `.dynsym`, `.dynstr`, `.gnu.hash`, `.hash`,
`.rela.*`, `.got`, `.plt`) are absent.

| Program header              | Permissions            | Backing                   | Contents                                                                                     |
| --------------------------- | ---------------------- | ------------------------- | -------------------------------------------------------------------------------------------- |
| `PT_PHDR`                   | `R--`                  | File                      | ELF program header table (used to derive load base under `PT_INTERP`)                        |
| `PT_INTERP` (exec only)     | `R--`                  | File (`.interp`)          | `/nix/store/.../bin/storeld-run`                                                             |
| `PT_LOAD` (`ro`)            | `R-X`                  | File (offset `0`, shared) | ELF headers, `.interp`, `.storeld`, `.relr.dyn`, `.text.storeld.imports`, `.text`, `.rodata` |
| `PT_LOAD` (`relro`)         | `RW-` then `PROT_READ` | File + anonymous tail     | `.data.rel.ro` + `uint64_t __storeld_slot_bases[nrefs]` (omitted when both empty)            |
| `PT_LOAD` (`rw`)            | `RW-`                  | File + anonymous `.bss`   | Ordinary writable `.data` and `.bss` (omitted when empty)                                    |
| `PT_STORELD` (`0x6574534c`) | `R--`                  | File (inside `ro`)        | `struct storeld_header`, `refs[]`, `imports[]`, `exports[]`, string table                    |
| `PT_GNU_STACK`              | `RW-`                  | —                         | Non-executable stack                                                                         |

Every offset stored inside `struct storeld_header` (`slots_off`, `entry`,
`refs_off`, `imports_off`, `exports_off`, `name_off`, `ref.path_off`,
`import.name_off`, `export.offset`, `export.name_off`) is relative to
`__storeld_header`, making every link-time offset 100% PIC-safe under `-pie`
with zero load-time relocations.

Key invariants enforced by `storeld-run`:

- ELF64 little-endian, host `e_machine` (`EM_X86_64 = 62`, `EM_AARCH64 = 183`),
  at least one `PT_LOAD` and one `PT_STORELD`.
- `magic == "STORELD1"`, `arch` matches host (`1` = `x86_64`, `2` = `aarch64`).
- `slots_size % 4096 == 0`. If `nrefs > 0`, `slots_off != 0`,
  `slots_size >= nrefs * 8`, and `(&hdr + slots_off)` is page-aligned. If
  `nrefs == 0`, `slots_off == 0` and `slots_size == 0` (zero slot pages).
- Every table (`refs`, `imports`, `exports`) and every NUL-terminated string
  (`name_off`, `refs[i].path_off`) lies strictly inside `[0, pt_storeld.p_filesz)`.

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
    addq  $offset, %r11          # target ELF vaddr (omitted if offset == 0)
    jmpq  *%r11
```

Size: 17 bytes, 3 instructions, 1 L1-hot load from the current image's slot base
table.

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

A storeld ELF image has **zero** dynamic symbol relocations (`.rela.plt`,
`.rela.dyn`, `.got` are absent). Intra-image relative relocations (global
pointer tables, `.data.rel.ro`, function pointer tables, and C++ vtables) are
supported via standard packed ELF `DT_RELR` (`.relr.dyn`):

- Intra-image code and data references use PC-relative addressing (`-fPIE -fvisibility=hidden`).
- Cross-image function calls (and global pointers to imported functions!) bind
  statically at build time to the local stub in `.text.storeld.imports`.
- 64-bit pointer initializers in `.data` and `.data.rel.ro` are packed by
  `ld.lld --pack-dyn-relocs=relr` into `.relr.dyn` and applied by `storeld-run`
  in a compact `+= base` pass before `mprotect(..., PROT_READ)` locks
  `.data.rel.ro` and `.storeld.slots`.
- `storeld check` rejects non-PIC 32-bit absolute relocations (`R_X86_64_32`,
  `R_X86_64_32S`, `R_AARCH64_ABS32`) and text/rodata relocations.

## Loader semantics (`storeld-run`)

`storeld-run` is itself a relocation-free static-PIE ELF (`ET_DYN`, zero dynamic
relocations) and runs in two modes:

- **Native `PT_INTERP` (`AT_BASE != 0`):** Linux maps the executable ELF and
  invokes `storeld-run` directly. `storeld-run` derives the root executable's
  load base from `AT_PHDR` and `PT_PHDR` and reads `PT_STORELD` straight from
  memory without reopening the root binary. (`STORELD_VERIFY=1` /
  `STORELD_STATS=1` enable verification or stats via environment variables.)
- **Direct CLI (`AT_BASE == 0`):** `storeld-run [--verify] [--stats] <root-elf> [args...]`
  opens and maps the root ELF itself (allowing `--verify` to hash the root file
  as well as every dependency).

In both modes:

1. **Closure discovery (BFS).** Walks every `refs[s].path` transitively,
   deduplicating shared store paths (such as `libc` in diamond dependency graphs).
2. **Optional cryptographic verification (`--verify`).** Computes SHA-256 over
   each ELF file on disk and checks it against the parent's `refs[s].hash`. Any
   mismatch aborts with exit code `126` before user code runs.
3. **Mapping.** For each referenced ELF, reserves `[0, max_end)` via anonymous
   `PROT_NONE` `mmap` (preserving full Linux ASLR) and maps every `PT_LOAD`
   segment with its ELF permissions (`R-X` file-backed and shared, `RW-`
   anonymous `.storeld.slots`, `RW-` `.data`/`.bss`).
4. **$O(\text{store paths})$ binding.** For each image with `nrefs > 0`, writes
   `__storeld_slot_bases[s] = refs[s]->base` for `0 <= s < nrefs` and immediately
   calls `mprotect(__storeld_slot_bases, slots_size, PROT_READ)`.
5. **Execution.** Invokes `entry(argc, argv)` and exits with its return status
   via `exit_group`.

## Auditing and diffing

- `storeld audit [--json] [--all] <elf...>` prints each ELF's architecture,
  SHA-256, `PT_INTERP`, segment layout, import-to-slot compression ratio,
  references, imports, and exports.
- `storeld diff <old.so> <new.so>` compares two builds of a store path and
  reports size delta, added/removed/changed references, and added/removed
  imports and exports.
