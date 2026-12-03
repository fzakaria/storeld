<p align="center">
  <img src="docs/img/mark.svg" width="96" height="96" alt="" />
</p>

<h1 align="center">storeld</h1>

<p align="center">
  <b>Store-path linking for Nix on Linux (x86_64 &amp; aarch64): O(symbols) &rarr; O(store paths).</b>
</p>

<p align="center">
  <a href="#why-this-exists">Why</a> ·
  <a href="#benchmarks">Benchmarks</a> ·
  <a href="#try-it">Try it</a> ·
  <a href="#using-it-in-nix">Using it in Nix</a> ·
  <a href="#how-it-works">How it works</a> ·
  <a href="#built-in-security-bonus">Security bonus</a> ·
  <a href="docs/spec.md">Specification</a> ·
  <a href="docs/design.md">Design</a>
</p>

<p align="center">
  <a href="https://github.com/fzakaria/storeld/actions/workflows/ci.yml"><img src="https://github.com/fzakaria/storeld/actions/workflows/ci.yml/badge.svg?branch=main" alt="ci" /></a>
</p>

Nix builds immutable packages with an exact dependency graph. Then you launch a
program and Linux throws all of that away: `ld.so` searches `/nix/store`,
resolves tens of thousands of symbol names that can never change, and patches
private copy-on-write GOT pages in every process.

**storeld links at the granularity of a store path, not a symbol.** Because every
referenced store path already exists in `/nix/store` when its dependents are
built, every imported symbol resolves once at build time to a constant
`(slot, offset)` pair. At startup, a **7.7 KB** freestanding Linux loader
(`storeld-run`) maps each store path directly from disk and writes **one 8-byte
base address per referenced store path**—then locks the table read-only before
`main()` runs.

No custom silicon. No patched binutils. No C source annotations. Just stock
`x86_64` and `aarch64` Linux code compiled with upstream `clang` and `lld`.

## Why this exists

Real programs on NixOS resolve **thousands to tens of thousands** of named
relocations at startup, even though they are built from only a handful of
immutable store paths:

| Program               | ELF named relocations (`O(symbols)`) | Store paths (`O(store paths)`) | Reduction |
| --------------------- | -----------------------------------: | -----------------------------: | --------: |
| `git`                 |                                  509 |                              6 |       85× |
| `sshd`                |                                  906 |                              7 |      129× |
| `curl`                |                                4,603 |                             16 |      288× |
| `python3`             |                                5,296 |                              3 |    1,765× |
| Firefox's `libxul.so` |                               31,071 |                             56 |      555× |
| `nix`                 |                               39,823 |                             59 |      675× |
| `clang`               |                               48,075 |                             10 |    4,808× |
| `qemu-system-riscv64` |                               56,111 |                            124 |      453× |

Even after eliminating library search ([Shrinkwrap](https://arxiv.org/abs/2211.05118))
and symbol-name lookup ([MatR](https://arxiv.org/abs/2501.06716)), ELF dynamic
linking still runs `ld.so`, still stores `.dynsym`/`.dynstr`/`.gnu.hash`/`.rela.*`,
and still patches `O(symbols)` GOT entries into private CoW pages on
every launch. Static linking avoids `ld.so`, but duplicates shared libraries
across every container on a host and forces gigabyte re-links on 1-line edits.

Store-path linking gives you **static-linking startup and simplicity** with
**dynamic-linking physical code sharing and incremental store-path deploys**.

## Benchmarks

`nix run .#bench` compiles the **exact same 5,000-symbol C workload** (10
libraries × 500 exported functions + `libc` + root app, zero source edits) both
as standard Linux ELF shared libraries (`ld.so`) and as storeld store-path images
(`storeld-run`), and measures them on real Linux (`x86_64`):

| Runtime                                      | Load-time fixups | Closure on disk | Startup (median) | Process RSS | Private Anon RAM |   Call throughput |
| -------------------------------------------- | ---------------: | --------------: | ---------------: | ----------: | ---------------: | ----------------: |
| ELF + `ld.so` (`BIND_NOW` / RELRO)           |            5,004 |      1,187.8 KB |       1,178.4 µs |    1,096 KB |           168 KB |      9.66 ns/call |
| ELF + `ld.so` (lazy PLT)                     |            5,004 |      1,187.8 KB |         874.8 µs |    1,104 KB |           172 KB |     11.34 ns/call |
| **storeld (`storeld-run`)**                  |           **11** |    **520.0 KB** |     **369.3 µs** |  **572 KB** |        **40 KB** | **10.84 ns/call** |
| **storeld (`storeld-run --verify` SHA-256)** |           **11** |    **520.0 KB** |       2,244.7 µs |  **568 KB** |        **36 KB** | **10.46 ns/call** |

- **455× fewer load-time fixups** (11 slot-base writes instead of 5,004 ELF relocations)
- **3.2× faster end-to-end startup** than Full RELRO (2.4× faster than lazy PLT, including `fork+exec`)
- **2.3× smaller on disk** (no `.dynsym`, `.dynstr`, `.gnu.hash`, `.rela.plt`, `.got.plt`, and `storeld-run` itself is **7.7 KB** vs. ~250 KB for `ld.so`)
- **4.2× less private dirty/anonymous RAM** per process (40 KB vs. 168 KB) and **1.9× lower RSS**

### Scaling sweep: `O(symbols)` vs. `O(store paths)`

`nix run .#bench-scale` sweeps **1,000 to 200,000** C++-mangled symbols across
**40 libraries**. Against modern Full RELRO (`BIND_NOW`) ELF linking, `ld.so`
grows linearly in both startup latency and private dirty RAM, while `storeld`
stays **completely flat**:

| Symbols | Libs | ELF `BIND_NOW` | **storeld** |   Speedup | ELF Anon RAM | **storeld Anon RAM** | ELF disk | **storeld disk** |
| ------: | ---: | -------------: | ----------: | --------: | -----------: | -------------------: | -------: | ---------------: |
|   1,000 |   40 |        3.04 ms | **0.91 ms** |      3.3× |       312 KB |            **52 KB** |   0.5 MB |       **0.3 MB** |
|  10,000 |   40 |        4.37 ms | **0.98 ms** |      4.5× |       380 KB |            **52 KB** |   4.5 MB |       **2.0 MB** |
|  50,000 |   40 |       11.77 ms | **0.97 ms** |     12.1× |       696 KB |            **52 KB** |  22.2 MB |       **9.2 MB** |
| 200,000 |   40 |       45.13 ms | **0.97 ms** | **46.6×** |     1,868 KB |            **56 KB** |  88.5 MB |      **36.7 MB** |

## Try it

Everything runs natively on `x86_64-linux` (and `aarch64` runs via `qemu-aarch64`)
using stock LLVM from nixpkgs—no custom toolchain build required:

```console
$ nix run github:fzakaria/storeld#bench        # 5,000-symbol ELF vs. storeld Linux benchmark
$ nix run github:fzakaria/storeld#bench-scale  # 1k -> 200k symbol scaling sweep across 40 libs
$ nix run github:fzakaria/storeld#farm         # minimal closure (farm -> cow -> libc), prints moo
$ nix run github:fzakaria/storeld#farm-aarch64 # same closure compiled and executed on aarch64
$ nix run github:fzakaria/storeld#sshd         # 5-store-path service closure with --verify --stats
$ nix run github:fzakaria/storeld#audit        # print hashes, slot tables, imports, exports
$ nix run github:fzakaria/storeld#diff         # diff xz-5.4.6 vs. xz-5.6.1 import tables
```

## Using it in Nix

Today, packages are declared with the `mkStorePath` builder in
[nix/store-path.nix](nix/store-path.nix). Dependencies are passed in
`references`—Nix builds them first, and `storeld` resolves every cross-package
import directly from the finished `.sld` images in `/nix/store`:

```nix
cow = mkStorePath {
  name = "cow-1.0";
  srcs = [ ./demo/farm/cow.c ];
  references = [ libc ];
  exports = [ "moo" ];
  headers = [ ./demo/farm/cow.h ];
};

farm = mkStorePath {
  name = "farm-1.0";
  srcs = [ ./demo/farm/farm.c ];
  references = [ cow ];
  exports = [ "main" ];
  entry = "main";
};
```

Each derivation places **only** `lib/<name>.sld` in its `out` output (headers
and debug ELF go in `dev`), and the `.sld` header embeds each dependency's full
`/nix/store/...` path—so `nix-store --query --references` automatically sees the
exact same dependency graph `storeld-run` loads:

```console
$ storeld-run --verify ${farm}/lib/farm-1.0.sld
moo
```

In a full Nixpkgs/NixOS integration, `mkStorePath` would be replaced by a
`stdenv` setup hook / `bintools` linker wrapper (like nixpkgs' existing
`ld-wrapper`) that intercepts the final link step in ordinary `mkDerivation`
builds, translates `-L`/`-l` flags pointing into `/nix/store` into `storeld`
`--ref` slots, and installs a thin wrapper (or Linux `binfmt_misc` handler)
invoking `storeld-run`.

## How it works

The core trick is a **PLT-like tail-call stub** that splits every target address
into `base + offset`. Instead of a per-symbol GOT entry holding the final
address of each function, `storeld` bakes each function's build-time constant
`+offset` into the read-only stub instruction stream so **every call into the
same store path shares one 8-byte base pointer** (`__storeld_slot_bases[slot]`).

1. **Build a store path into a flat image (`storeld`).** Upstream `clang`
   compiles unmodified C with `-fPIE -fvisibility=hidden`. `storeld` reads the
   already-built dependency images in `/nix/store`, resolves every undefined
   symbol to `(slot, offset)`, and emits:
   - a read-only header holding each reference's SHA-256 and `/nix/store` path,
   - a 1-page slot base table (`__storeld_slot_bases[nrefs]`, absent for leaf
     libraries with `nrefs == 0`),
   - one stock-ISA tail-call stub per imported function.

   On `x86_64` (17 bytes, 3 instructions):

   ```asm
   0000000000000130 <moo>:
       mov  r11, qword ptr [rip + 0xec9]  # __storeld_slot_bases[0] (L1-hot!)
       add  r11, 0x150                    # build-time constant offset
       jmp  r11
   ```

   On `aarch64` (16 bytes, 4 instructions):

   ```asm
   0000000000000128 <moo>:
       adrp x16, 0x1000                   # __storeld_slot_bases[0]
       ldr  x16, [x16]
       add  x16, x16, #0x138              # build-time constant offset
       br   x16
   ```

2. **Load and bind in `O(store paths)` (`storeld-run`).** `storeld-run` is a
   ~300-line freestanding static Linux binary (7.7 KB, zero libc, zero `ld.so`).
   It walks the reference graph in `/nix/store`, `mmap`s every image's `R-X`
   segment straight from disk (100% shared across processes), writes one base
   address per direct reference, calls `mprotect(PROT_READ)` on every slot
   table, and jumps straight to `main(argc, argv)`.

## Built-in security bonus

Keeping the Nix dependency graph alive as an immutable load-time structure
delivers four security properties without any C annotations or runtime overhead:

- **No `ld.so`, no IFUNC window, no writable GOT.** Every slot base table is
  locked `PROT_READ` before a single user instruction executes (the exact
  pre-RELRO window the 2024 `xz` backdoor used does not exist). `checks.ro-slots`
  verifies that writing to `__storeld_slot_bases` raises `SIGSEGV`.
- **Diffable supply-chain authority (`storeld diff`).** Because there is no
  `dlopen` or runtime symbol resolution, any new cross-package call appears in
  the immutable import table:
  ```console
  $ nix run .#diff
  --- /nix/store/...-xz-5.4.6-x86_64/lib/xz-5.4.6.sld  (b95d493ce1d5)
  +++ /nix/store/...-xz-5.6.1-x86_64/lib/xz-5.6.1.sld  (1de210bb03c3)
  size: 4096 -> 4096 bytes (+0)
  + ref    77a35f24409e  /nix/store/...-libc-2.40-x86_64/lib/libc-2.40.sld
  + import run_shell            <- libc-2.40-x86_64 + 0x140
    exports: unchanged
  ```
- **Single-hash closure attestation (`storeld-run --verify`).** Each image header
  pins the SHA-256 of its references, so the root hash covers every byte of the
  entire closure. Flipping one byte in any dependency is refused before `main()`
  runs (`checks.tampered`).
- **Path to optional hardware isolation.** Because every cross-store-path call
  is already explicit in `(slot, offset)` tables, future hardware (RISC-V
  module-indexed calls or CHERI-RVY) can attach memory compartmentalization to
  the exact same Nix graph. See [docs/design.md](docs/design.md).

## Development

```console
$ nix flake check -L   # x86_64 & aarch64 execution, --verify, SIGSEGV ro-slots, diff, bench
$ nix fmt              # format C, Python, Markdown, and Nix
$ nix develop          # shell with clang, lld, llvm-bintools, storeld, storeld-run, qemu-aarch64
```

| Directory  | Contents                                                                                |
| ---------- | --------------------------------------------------------------------------------------- |
| `include/` | The `STORELD1` binary format header (`include/storeld/image.h`)                         |
| `loader/`  | Freestanding Linux loader `storeld-run` (`x86_64` & `aarch64`, 7.7 KB static)           |
| `tools/`   | `storeld`, linker script `image.ld`, benchmark generator/runner, NixOS script           |
| `demo/`    | Plain unmodified C demos (`farm`, `sshd`, `libc`, `libcrypto`, `libsystemd`, `liblzma`) |
| `tests/`   | Read-only slot-table fault test (`ro_slots.c`)                                          |
| `nix/`     | `mkStorePath`, loader, demos, traditional ELF comparison, benchmark                     |
| `docs/`    | [Specification](docs/spec.md), [design notes](docs/design.md), NixOS CSVs               |

## Credits

This project continues my dissertation,
[Exploiting Stability in Software Systems](https://escholarship.org/uc/item/5cd970wn),
and builds directly on [Shrinkwrap](https://arxiv.org/abs/2211.05118) and
[MatR](https://arxiv.org/abs/2501.06716).

## License

MIT. See [LICENSE](LICENSE).
