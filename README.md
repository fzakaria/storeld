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

**storeld links at the granularity of a store path, not a symbol—inside standard
Linux ELF binaries.** Because every referenced store path already exists in
`/nix/store` when its dependents are built, every imported symbol resolves once
at build time to a constant `(slot, offset)` pair stored in a read-only
`.storeld` ELF section (`PT_STORELD`). Executables set standard ELF
`PT_INTERP = storeld-run`: a **9.9 KB** freestanding static-PIE interpreter
(zero libc, zero `ld.so`) that maps each referenced ELF from disk, writes **one
8-byte base address per referenced store path**, and locks the slot table
read-only before `main()` runs.

Standard ELF tools (`llvm-readelf`, `llvm-objdump`, `gdb`, `file`, native Linux
`execve()`) all keep working. No custom silicon. No patched binutils. No C
source annotations. Just stock `x86_64` and `aarch64` Linux ELF64 binaries
compiled with upstream `clang` and `lld`.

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
**dynamic-linking physical code sharing and incremental store-path deploys**—while
staying inside standard Linux ELF64.

## Benchmarks

`nix run .#bench` compiles the **exact same 5,000-symbol C workload** (10
libraries × 500 exported functions + `libc` + root app, zero source edits) both
as standard dynamic ELF (`ld.so`) and as store-path-linked ELF (`PT_INTERP = storeld-run`),
and measures both directly via Linux `execve()` on `x86_64`:

| Runtime                                      | Load-time fixups | Closure on disk | Startup (median) | Process RSS | Private Anon RAM |   Call throughput |
| -------------------------------------------- | ---------------: | --------------: | ---------------: | ----------: | ---------------: | ----------------: |
| ELF + `ld.so` (`BIND_NOW` / RELRO)           |            5,004 |      1,187.8 KB |       1,105.6 µs |    1,096 KB |           164 KB |      9.81 ns/call |
| ELF + `ld.so` (lazy PLT)                     |            5,004 |      1,187.8 KB |         863.3 µs |    1,096 KB |           168 KB |     11.06 ns/call |
| **storeld (`PT_INTERP = storeld-run`)**      |           **11** |    **808.7 KB** |     **363.0 µs** |  **436 KB** |        **36 KB** | **10.14 ns/call** |
| **storeld (`storeld-run --verify` SHA-256)** |           **11** |    **808.7 KB** |       3,206.2 µs |  **440 KB** |        **40 KB** |  **9.99 ns/call** |

- **455× fewer load-time fixups** (11 slot-base writes instead of 5,004 ELF relocations)
- **3.0× faster end-to-end startup** than Full RELRO (2.4× faster than lazy PLT, including `fork+exec`)
- **4.6× less private dirty/anonymous RAM** per process (36 KB vs. 164 KB) and **2.5× lower RSS** (436 KB vs. 1,096 KB)
- **379 KB smaller on disk** even with full unstripped `.symtab`/`.strtab` kept in both (no `.dynsym`, `.dynstr`, `.gnu.hash`, `.rela.plt`, `.got.plt`, and `storeld-run` itself is **9.9 KB** vs. ~250 KB for `ld.so`)

### Scaling sweep: `O(symbols)` vs. `O(store paths)`

`nix run .#bench-scale` sweeps **1,000 to 200,000** C++-mangled symbols across
**40 libraries**. Against modern Full RELRO (`BIND_NOW`) ELF linking, `ld.so`
grows linearly in both startup latency and private dirty RAM, while `storeld`
stays **completely flat**:

| Symbols | Libs | ELF `BIND_NOW` | **storeld** |   Speedup | ELF Anon RAM | **storeld Anon RAM** | ELF disk | **storeld disk** |
| ------: | ---: | -------------: | ----------: | --------: | -----------: | -------------------: | -------: | ---------------: |
|   1,000 |   40 |        2.84 ms | **0.94 ms** |      3.0× |       312 KB |            **56 KB** |   0.5 MB |       **0.5 MB** |
|  10,000 |   40 |        4.30 ms | **0.79 ms** |      5.4× |       376 KB |            **60 KB** |   4.5 MB |       **3.8 MB** |
|  50,000 |   40 |       12.25 ms | **0.84 ms** |     14.6× |       696 KB |            **60 KB** |  22.2 MB |      **18.3 MB** |
| 200,000 |   40 |       43.38 ms | **0.88 ms** | **49.1×** |     1,868 KB |            **60 KB** |  88.5 MB |      **73.0 MB** |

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

Add `storeldHook` to `nativeBuildInputs` in an ordinary
`pkgs.stdenv.mkDerivation`. The setup hook sets `CC=storeld-cc`, discovers
`buildInputs` headers and libraries automatically, and links standard
`$CC -shared` / `$CC -lfoo` invocations into store-path-linked ELF64 binaries:

```nix
cow = pkgs.stdenv.mkDerivation {
  name = "cow-1.0";
  src = ./demo/farm;
  nativeBuildInputs = [ storeldHook ];
  buildInputs = [ libc ];
  buildPhase = "$CC -shared -o libcow.so cow.c -lc";
  installPhase = ''
    install -D libcow.so $out/lib/libcow.so
    install -D cow.h $out/include/cow.h
  '';
};

farm = pkgs.stdenv.mkDerivation {
  name = "farm-1.0";
  src = ./demo/farm;
  nativeBuildInputs = [ storeldHook ];
  buildInputs = [ cow ];
  buildPhase = "$CC -o farm farm.c -lcow";
  installPhase = "install -D -m755 farm $out/bin/farm";
};
```

Executables set standard ELF `PT_INTERP = /nix/store/.../bin/storeld-run`, so
Linux maps the executable and invokes `storeld-run` directly on `execve()`—and
standard tools like `llvm-readelf` and `llvm-objdump` work out of the box:

```console
$ nix build github:fzakaria/storeld#farm-stdenv
$ ./result/bin/farm
moo
$ llvm-readelf -l ./result/bin/farm | grep -E 'INTERP|interpreter|0x6574534c'
  INTERP         0x0001c8 0x00000000000001c8 ...
      [Requesting program interpreter: /nix/store/…-storeld-run-x86_64/bin/storeld-run]
  <unknown>: 0x6574534c 0x000218 0x0000000000000218 ...
$ llvm-readelf --relocs ./result/bin/farm
There are no relocations in this file.
$ nix-store --query --references ./result
/nix/store/…-cow-stdenv-1.0
/nix/store/…-storeld-run-x86_64
/nix/store/…-farm-stdenv-1.0
```

## How it works

The core trick is a **PLT-like tail-call stub** that splits every target address
into `base + offset`. Instead of a per-symbol GOT entry holding the final
address of each function, `storeld` bakes each function's build-time constant
`+offset` into the read-only stub instruction stream so **every call into the
same store path shares one 8-byte base pointer** (`__storeld_slot_bases[slot]`).

1. **Link a store path as a relocation-free ELF (`storeld`).** Upstream `clang`
   compiles unmodified C with `-fPIE -fvisibility=hidden`. `storeld glue` reads
   the `.storeld` section of already-built dependency `.so` files in
   `/nix/store`, resolves every undefined symbol to `(slot, offset)`, and emits
   `glue.s` containing:
   - `.interp` (`PT_INTERP = storeld-run`, for executables),
   - a read-only `.storeld` section (`PT_STORELD = 0x6574534c`) holding each
     reference's SHA-256 and `/nix/store` path plus the import/export tables,
   - a 1-page `NOLOAD` `.storeld.slots` section (`__storeld_slot_bases[nrefs]`,
     zero bytes on disk, omitted for leaf libraries with `nrefs == 0`),
   - one stock-ISA tail-call stub per imported function.

   Stock `ld.lld -pie --no-dynamic-linker` links `glue.o` and your object files
   into a standard Linux ELF64 PIE/DSO with zero `.dynsym`, zero `.rela.*`, zero
   `.got`, and zero `.plt`.

   On `x86_64` (`llvm-objdump -d ./result/bin/farm`, 17 bytes, 3 instructions):

   ```asm
   0000000000000320 <moo>:
       movq  0xcd9(%rip), %r11  # __storeld_slot_bases[0] (L1-hot!)
       addq  $0x2c0, %r11       # build-time constant vaddr in libcow.so
       jmpq  *%r11
   ```

   On `aarch64` (16 bytes, 4 instructions):

   ```asm
   0000000000000320 <moo>:
       adrp  x16, __storeld_slot_bases
       ldr   x16, [x16, #:lo12:__storeld_slot_bases]
       add   x16, x16, #0x2c0   # build-time constant vaddr in libcow.so
       br    x16
   ```

2. **Load and bind in `O(store paths)` (`storeld-run`).** `storeld-run` is a
   ~400-line freestanding static-PIE Linux ELF interpreter (9.9 KB stripped,
   zero libc, zero `ld.so`, zero dynamic relocations). Invoked natively via
   `PT_INTERP` (or directly via CLI for `--verify`/`--stats`), it reads
   `PT_STORELD`, walks the reference graph in `/nix/store`, maps each
   referenced ELF's `PT_LOAD` segments from disk (code 100% shared across
   processes), writes one base address per direct reference, calls
   `mprotect(PROT_READ)` on every slot table, and jumps straight to `main(argc, argv)`.

## Built-in security bonus

Keeping the Nix dependency graph alive as an immutable `.storeld` ELF section
delivers four security properties without any C annotations or runtime overhead:

- **No `ld.so`, no IFUNC window, no writable GOT.** Every slot base table is
  locked `PROT_READ` before a single user instruction executes (the exact
  pre-RELRO window the 2024 `xz` backdoor used does not exist). `checks.ro-slots`
  verifies that writing to `__storeld_slot_bases` raises `SIGSEGV`.
- **Diffable supply-chain authority (`storeld diff`).** Because there is no
  `dlopen` or runtime symbol resolution, any new cross-package call appears in
  the immutable `.storeld` import table:
  ```console
  $ nix run .#diff
  --- /nix/store/…-xz-5.4.6-x86_64/lib/xz-5.4.6.so  (61cea7882837)
  +++ /nix/store/…-xz-5.6.1-x86_64/lib/xz-5.6.1.so  (eae9bf842dd9)
  size: 5160 -> 5384 bytes (+224)
  + ref    e874727e852b  /nix/store/…-libc-2.40-x86_64/lib/libc-2.40.so
  + import run_shell            <- libc-2.40-x86_64 + 0x2c0
    exports: unchanged
  ```
- **Single-hash closure attestation (`storeld-run --verify`).** Each `.storeld`
  section pins the SHA-256 of every referenced ELF file on disk, so the root
  hash covers every byte of the entire closure. Flipping one byte in any
  dependency is refused before `main()` runs (`checks.tampered`).
- **Path to optional hardware isolation.** Because every cross-store-path call
  is already explicit in `(slot, offset)` tables, future hardware (RISC-V
  module-indexed calls or CHERI-RVY) can attach memory compartmentalization to
  the exact same Nix graph. See [docs/design.md](docs/design.md).

## Development

```console
$ nix flake check -L   # x86_64 & aarch64 PT_INTERP execution, --verify, ro-slots, diff, bench, stdenv
$ nix fmt              # format C, Python, Markdown, and Nix
$ nix develop          # shell with clang, lld, llvm-bintools, storeld, storeld-run, qemu-aarch64
```

| Directory  | Contents                                                                                |
| ---------- | --------------------------------------------------------------------------------------- |
| `include/` | The `.storeld` section metadata header (`include/storeld/image.h`)                      |
| `loader/`  | Freestanding ELF interpreter `storeld-run` (`x86_64` & `aarch64`, 9.9 KB static PIE)    |
| `tools/`   | `storeld`, `storeld-cc`, linker scripts `image.ld`/`exec.ld`, benchmarks, NixOS script  |
| `demo/`    | Plain unmodified C demos (`farm`, `sshd`, `libc`, `libcrypto`, `libsystemd`, `liblzma`) |
| `tests/`   | Read-only slot-table fault test (`ro_slots.c`)                                          |
| `nix/`     | `mkStorePath`, `storeldHook`, loader, demos, traditional ELF comparison, benchmarks     |
| `docs/`    | [Specification](docs/spec.md), [design notes](docs/design.md), NixOS CSVs               |

## Credits

This project continues my dissertation,
[Exploiting Stability in Software Systems](https://escholarship.org/uc/item/5cd970wn),
and builds directly on [Shrinkwrap](https://arxiv.org/abs/2211.05118) and
[MatR](https://arxiv.org/abs/2501.06716).

## License

MIT. See [LICENSE](LICENSE).
