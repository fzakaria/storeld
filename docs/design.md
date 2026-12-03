# Design notes

[spec.md](spec.md) specifies the storeld image format and loader. This document
explains where the idea comes from, why it goes a layer below MatR, why it
targets stock `x86_64` and `aarch64` Linux rather than a custom CPU ISA, what
the real measurements show, what remains open, and what minimal hardware
support could eliminate next.

## From Shrinkwrap and MatR to Store-Path Linking

My dissertation, [Exploiting Stability in Software Systems][dissertation],
starts from a simple observation: managed systems change at _management times_
(installs, upgrades) and stay fixed during the _execution epochs_ in between.
Dynamic linking ignores this and re-discovers everything on every process
launch.

Each step moves another piece of that work out of process startup:

1. **[Shrinkwrap][shrinkwrap]** moves _library search_ to management time by
   rewriting `RUNPATH` / `DT_NEEDED` into exact paths—eliminating filesystem
   probes.
2. **[MatR][matr]** moves _symbol lookup_ to management time by pre-computing
   which library satisfies each relocation once per epoch—making dynamic
   linking 2.19× faster across Clang, LibreOffice, and Pynamic.
3. **storeld** asks: _in an immutable store like Nix, where epochs never end, why
   do we still run `ld.so` and bind individual symbols at all?_

Even after MatR eliminates symbol-name hashing, ELF dynamic linking still pays
an **$O(\text{imported symbols})$** tax on every process launch:

- `ld.so` (~30K+ LOC) must be mapped and executed on every `execve()`.
- Every library carries `.dynsym`, `.dynstr`, `.gnu.hash`, `.rela.plt`,
  `.plt`, and `.got.plt`.
- `ld.so` still writes **thousands to tens of thousands** of individual GOT
  pointers into private copy-on-write pages per process (`clang`: 48,075;
  `nix`: 39,823; `qemu`: 56,111).
- Those patched pages become unshareable dirty RAM per process, and calling
  across a large library scatters D-cache traffic across hundreds of GOT cache
  lines.

## The hyperscaler dilemma: static vs. dynamic

Hyperscalers (Meta, Google, AWS) and Nix users both hit the same wall:

- **Static linking** avoids `ld.so`, eliminates startup relocation cost, and
  makes calls direct—but destroys **physical code sharing** across the 20–200
  containers/services running on one host (duplicating `glibc`, `openssl`,
  `folly`, `protobuf`, `zstd` in DRAM, L3, I-cache, and iTLB) and turns every
  1-line edit into a slow re-link and multi-hundred-megabyte deploy.
- **Dynamic linking** shares physical code pages and enables small incremental
  deploys—but drags back `ld.so`, $O(\text{symbols})$ startup latency, and
  tens of megabytes of private CoW GOT/vtable pages per process.

Apple sidesteps this on macOS/iOS with `dyld_shared_cache` (pre-linking every
system library at fixed global addresses), but that requires one monolithic OS
image and breaks as soon as two containers on the same host need different
versions of `openssl` or want ASLR.

**Store-path linking resolves this tension.** Because every Nix store path is
immutable, every function's byte offset inside its store path is fixed when
that store path is built. The _only_ thing that varies per process (for ASLR
and arbitrary closure composition) is each store path's runtime base address.
There are orders of magnitude fewer store paths than symbols:

| Program               | ELF named relocations (`O(symbols)`) | Store paths (`O(store paths)`) | Median refs / store path | Reduction |
| --------------------- | -----------------------------------: | -----------------------------: | -----------------------: | --------: |
| `git`                 |                                  509 |                              6 |                        1 |       85× |
| `sshd`                |                                  906 |                              7 |                        1 |      129× |
| `curl`                |                                4,603 |                             16 |                        1 |      288× |
| `python3`             |                                5,296 |                              3 |                        1 |    1,765× |
| Firefox's `libxul.so` |                               31,071 |                             56 |                        2 |      555× |
| `nix`                 |                               39,823 |                             59 |                        2 |      675× |
| `clang`               |                               48,075 |                             10 |                        2 |    4,808× |
| `qemu-system-riscv64` |                               56,111 |                            124 |                        2 |      453× |

Counts come from [tools/measure-linkage.py](../tools/measure-linkage.py) over
real NixOS binaries ([measurements/relocations.csv](measurements/relocations.csv),
[measurements/reach.csv](measurements/reach.csv)). Notice the median column: a
typical library only references **1 or 2** other store paths, so its entire
runtime slot base table fits in **8–16 bytes** of L1 D-cache.

## Design choices

### Why stock x86_64 and aarch64 instead of a custom RISC-V ISA

An earlier prototype of storeld (v0.1–v0.2) invented a 7-instruction + 2-hint
RISC-V extension (`xcall`, `xtail`, `xret`, `xlend`, `xlendw`, `xcheck`,
`xcheckw`, `xentry`, `xshare`), patched GNU binutils, and emulated instructions
via M-mode PMP traps at ~1,900 instructions per call.

Reviewing that design exposed three fatal flaws:

1. **Unusable ergonomics.** Four of the seven instructions (`xlend`/`xcheck`)
   were an admitted stand-in for CHERI capabilities that required rewriting
   every C function boundary by hand and broke structs containing pointers.
2. **Nobody has custom Nix silicon.** Leading with custom opcodes meant Nix
   users could neither run real programs nor measure real performance on Linux.
3. **Most of the win doesn't need custom hardware.** Moving linkage from
   $O(\text{symbols})$ to $O(\text{store paths})$, deleting `ld.so`, locking
   linkage read-only before `main()`, and hashing closures all work on stock
   `x86_64` and `aarch64` CPUs **today**—with zero C source changes and zero
   patched compilers/assemblers.

### One slot base table per store path, locked read-only

Each store path with `nrefs > 0` allocates one 4 KB `.storeld.slots` page holding
`uint64_t __storeld_slot_bases[nrefs]`. Leaf store paths (`nrefs == 0`, such as
`libc` or `libcrypto`) allocate **zero** slot pages.

`storeld-run` populates the `nrefs` base pointers in a single tight loop and
immediately calls `mprotect(slots, slots_size, PROT_READ)` before jumping to
`main()`. Because there is no `ld.so`, there are **no IFUNC resolvers** running
while linkage is writable—eliminating the exact pre-RELRO window the 2024
[xz backdoor][xz-freund] used to hook `RSA_public_decrypt` despite Full RELRO.

### References pin SHA-256, not input-addressed store hashes

Nixpkgs store paths are input-addressed: the hash in `/nix/store/<hash>-foo`
hashes the build recipe, not the output bytes. An storeld import's `offset` is
only valid for exact output bytes, so each `storeld_ref` embeds the **SHA-256 of
the referenced image file** next to its `/nix/store` path string.

- The `/nix/store` path lets Nix's reference scanner discover dependencies
  automatically and lets `storeld-run` open files directly from `/nix/store`.
- The SHA-256 lets `storeld-run --verify` authenticate the entire closure from one
  root hash, refusing any byte-level mismatch or tampering before `main()` runs.
- Under [content-addressed derivations][ca], the store path and image identity
  naturally align.

## Measured Linux results

To measure the real cost on Linux without glibc initialization noise,
`nix run .#bench` compiles the **exact same 5,000-symbol C workload** (10
libraries × 500 exported functions + `libc` + root app) both as standard
dynamic ELF libraries (`ld-linux-x86-64.so.2`) and as store-path-linked ELF
binaries (`PT_INTERP = storeld-run`), launching both directly via Linux `execve()`:

| Runtime                                  | Fixups | Closure on disk | Startup (med) |      RSS | Anon RAM |      Dispatch |
| ---------------------------------------- | -----: | --------------: | ------------: | -------: | -------: | ------------: |
| ELF + `ld.so` (`BIND_NOW` / Full RELRO)  |  5,004 |      1,187.8 KB |    1,105.6 µs | 1,096 KB |   164 KB |  9.81 ns/call |
| ELF + `ld.so` (lazy PLT)                 |  5,004 |      1,187.8 KB |      863.3 µs | 1,096 KB |   168 KB | 11.06 ns/call |
| storeld (`PT_INTERP = storeld-run`)      |     11 |        808.7 KB |      363.0 µs |   436 KB |    36 KB | 10.14 ns/call |
| storeld (`storeld-run --verify` SHA-256) |     11 |        808.7 KB |    3,206.2 µs |   440 KB |    40 KB |  9.99 ns/call |

Highlights:

- **Startup:** 3.0× faster than Full RELRO (2.4× faster than lazy PLT), even
  though ~250 µs of the 363 µs is irreducible Linux `fork+exec` overhead.
  Subtracting `fork+exec`, linking itself drops by roughly an order of
  magnitude.
- **Memory:** 4.6× less private anonymous/dirty RAM per process (36 KB vs.
  164 KB) and 2.5× lower total RSS (436 KB vs. 1,096 KB). On a dense host
  running 100 containers, that difference scales linearly with process count.
- **Disk & loader footprint:** 379 KB smaller on disk (808.7 KB vs. 1,187.8 KB)
  even with full unstripped `.symtab`/`.strtab` kept in both (so `llvm-objdump`
  and `gdb` work out of the box), because `.dynsym`, `.dynstr`, `.gnu.hash`,
  `.rela.plt`, and `.got.plt` disappear, and `storeld-run` itself is a **9.9 KB**
  static-PIE ELF interpreter.
- **Verification tradeoff:** Hashing 809 KB in userspace (`--verify`) adds
  ~2.8 ms. On production Linux systems, kernel-cached [fs-verity][fs-verity]
  with [IPE][ipe] verifies pages once in the page cache rather than per launch.

### Scaling from 1,000 to 200,000 symbols (`nix run .#bench-scale`)

Across 40 libraries with realistic C++-length mangled symbol names, `ld.so`
scales linearly in both startup time and private anonymous RAM, while `storeld`
stays completely flat across a 200× increase in symbols:

| Symbols | Libs | ELF `BIND_NOW` | ELF lazy | storeld | Speedup | ELF Anon RAM | storeld Anon RAM | ELF disk | storeld disk |
| ------: | ---: | -------------: | -------: | ------: | ------: | -----------: | ---------------: | -------: | -----------: |
|   1,000 |   40 |        2.84 ms |  2.54 ms | 0.94 ms |    3.0× |       312 KB |            56 KB |   0.5 MB |       0.5 MB |
|  10,000 |   40 |        4.30 ms |  2.78 ms | 0.79 ms |    5.4× |       376 KB |            60 KB |   4.5 MB |       3.8 MB |
|  50,000 |   40 |       12.25 ms |  3.46 ms | 0.84 ms |   14.6× |       696 KB |            60 KB |  22.2 MB |      18.3 MB |
| 200,000 |   40 |       43.38 ms |  5.82 ms | 0.88 ms |   49.1× |     1,868 KB |            60 KB |  88.5 MB |      73.0 MB |

At 200,000 symbols, `storeld` starts **49.1× faster** than Full RELRO (and
**6.6× faster** than lazy PLT, even though lazy PLT resolves zero symbols in
`noop`), uses **31.1× less private anonymous RAM** (60 KB vs. 1,868 KB), and
saves **15.5 MB on disk** even while keeping full unstripped `.symtab`/`.strtab`
for `objdump` and `gdb`.

## Built-in security & auditability

Even without memory isolation, store-path linking strengthens the supply chain:

- **Auditable, diffable edges:** `storeld audit` prints every reference,
  import, and export without disassembling code. `storeld diff` compares two
  versions of a package (e.g., `xz-5.4.6` vs. `xz-5.6.1`) and immediately flags
  added references or unexpected imports like `+ import run_shell`.
- **No dynamic linker attack surface:** `ld.so`, `LD_PRELOAD`, IFUNC resolvers,
  and writable GOT entries are gone.
- **Whole-closure measurement:** One 32-byte root SHA-256 transitively pins
  every byte of every dependency.

## What software alone leaves on the table (Future hardware outlook)

Once pure software reduces linking from $O(\text{symbols})$ to
$O(\text{store paths})$, exactly **three** small residual costs remain:

1. **One anonymous slot-table page per non-leaf store path** (4 KB per library
   even when only 8–32 bytes are used).
2. **A 16–17 byte indirect-branch stub (`jmp *%r11` / `br x16`)** that still
   uses the BTB/indirect branch predictor and Spectre v2 mitigations, even
   though the target is architecturally constant for the life of the process.
3. **Optional memory compartmentalization** (stopping a compromised library in
   the same address space from reading a sibling library's memory).

If a future hyperscaler CPU (e.g., RISC-V or ARM) wanted to eliminate even
those three residuals, it would need only **3 minimal instructions**—not a
CISC security monitor:

- `xcall rd, n`: hardware-cached `(slot, offset)` call using a small Store-Base
  Cache (4-byte stub, zero CoW pages, zero BTB/Spectre v2 pollution, switches
  active module ID + shadow-stack return).
- `xret`: pops the cross-module shadow stack (giving `Zicfiss`-style CFI).
- `xaddr rd, n`: computes `base[slot] + offset` for cross-library data/vtables.

And when paired with real hardware capabilities ([CHERI / RVY][cheri]), those
exact store-path boundaries become zero-annotation memory compartments
automatically—using the Nix dependency graph that already exists.

## Open problems for full Nixpkgs adoption

- **Relative C++ vtables (optional optimization):** Global pointers, function
  pointer tables, `.data.rel.ro`, and classic C++ vtables already work via
  `storeld-run`'s packed `DT_RELR` (`.relr.dyn`) pass (`checks.relr-x86_64` and
  `checks.relr-aarch64`). Compiling C++ with
  `-fexperimental-relative-c++-abi-vtables` can further shrink `R` by turning
  vtable entries into read-only 32-bit PC-relative offsets.
- **Imported data symbols:** Symbols like `stdout` or `environ` (as opposed to
  `errno`, which is already a function) need either accessor functions or a
  data-import stub (`slot_base[slot] + data_offset`).
- **Dynamic plugins (`dlopen`), `LD_PRELOAD`, and JITs:** Every cross-package
  edge is fixed at build time; runtime-discovered plugins would need to load as
  a separate closure root.
- **Full POSIX runtime:** Thread-local storage (TLS), signals, C++ exceptions
  across store paths, and packaging `glibc`/`musl` itself as a store-path image.
- **Demand-paged verification:** Hashing whole files on load costs ~1.9 ms per
  520 KB; production loaders should verify per-page Merkle trees (`fs-verity`).

[dissertation]: https://escholarship.org/uc/item/5cd970wn
[shrinkwrap]: https://arxiv.org/abs/2211.05118
[matr]: https://arxiv.org/abs/2501.06716
[xz-freund]: https://www.openwall.com/lists/oss-security/2024/03/29/4
[cheri]: https://www.cl.cam.ac.uk/research/security/ctsrd/cheri/
[fs-verity]: https://docs.kernel.org/filesystems/fsverity.html
[ipe]: https://docs.kernel.org/admin-guide/LSM/ipe.html
[ca]: https://fzakaria.com/2025/03/08/demystifying-nix-s-intensional-model
