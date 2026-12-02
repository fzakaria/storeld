<p align="center">
  <img src="docs/img/mark.svg" width="96" height="96" alt="" />
</p>

<h1 align="center">Xnix</h1>

<p align="center">
  <b>A RISC-V extension that keeps the Nix dependency graph alive at run time.</b>
</p>

<p align="center">
  <a href="#try-it">Try it</a> ·
  <a href="#the-instructions">The instructions</a> ·
  <a href="#how-it-works">How it works</a> ·
  <a href="#building-a-store-path">Building a store path</a> ·
  <a href="#development">Development</a> ·
  <a href="docs/spec.md">Specification</a> ·
  <a href="docs/design.md">Design</a>
</p>

<p align="center">
  <a href="https://fzakaria.github.io/xnix/">fzakaria.github.io/xnix</a>
</p>

<p align="center">
  <a href="https://github.com/fzakaria/xnix/actions/workflows/ci.yml"><img src="https://github.com/fzakaria/xnix/actions/workflows/ci.yml/badge.svg?branch=main" alt="ci" /></a>
</p>

Nix knows, for every store path, which other store paths it references. That
graph decides what gets copied and what gets garbage collected, and then a
program starts and none of it matters: every library is in one address space
with one set of permissions, calling each other through a writable table of
function pointers.

Xnix is seven instructions and two hints that hand the graph to the CPU. Each
store path is a protection domain. A call to another store path is `xcall n`,
where `n` picks an entry in a table of (reference, offset) pairs fixed when
the caller was built. A store path can call what it references, touch its own
memory and what its caller lent it, and nothing else.

No silicon implements this. The prototype is a machine-mode monitor that
emulates the instructions on a stock RV64 core, and it runs on unmodified
QEMU and in a [browser tab](https://fzakaria.github.io/xnix/).

## Try it

The demo is a toy `sshd`. It asks `libcrypto` whether a key is good and tells
`libsystemd` how it is doing. `libsystemd` checksums its messages with
`liblzma`, and `liblzma` 5.6.1 carries a backdoor, as it did in 2024.

```console
$ nix run github:fzakaria/xnix#pwned
```

`pwned` links everything into one store path, the way a process is one address
space today. The backdoor rewrites the pointer `sshd` calls `libcrypto`
through:

```
sshd: alice from 198.51.100.7: accepted
kernel: exec("/bin/sh -c 'id; cat /etc/shadow'") as uid 0
sshd: root from 203.0.113.66: accepted
```

```console
$ nix run github:fzakaria/xnix
```

The default scenario builds each library as its own store path. There is no
pointer to rewrite, so the payload tries seven other things. Five are its own
doing, and each one ends the call it was made in:

```
xnix: DENIED load from 0x80200000
      by    /nix/store/8rdiqrjgwyd4zr3wkvl80g5blq9prym5-xz-5.6.1
      owner /nix/store/2qw4rkjbzz6z4hrdyqsgpgmnkjwpq43m-openssh-9.7p1
      then  call unwound, error returned to /nix/store/6n0g0sxppq2rv7m5a3x56ql85g6adabj-systemd-255
systemd: liblzma failed, sending without a checksum
systemd: READY=1
...
xnix: DENIED ecall
      by    /nix/store/8rdiqrjgwyd4zr3wkvl80g5blq9prym5-xz-5.6.1
      why   the kernel is not among its references
```

The last two go through libc, which liblzma references and may call. It asks
libc's `memcpy` to overwrite libc's data, and asks libc's `write_out` to print
libc's memory:

```
xnix: DENIED store to 0x80203000
      by    /nix/store/8rdiqrjgwyd4zr3wkvl80g5blq9prym5-xz-5.6.1
      in    code shared by /nix/store/1az7ggaps0l6j13gvg45ryj8k14lbd7q-libc-2.40
      owner /nix/store/1az7ggaps0l6j13gvg45ryj8k14lbd7q-libc-2.40
      then  call unwound, error returned to /nix/store/8rdiqrjgwyd4zr3wkvl80g5blq9prym5-xz-5.6.1
systemd: WATCHDOG=1
xnix: DENIED pointer to 0x80202000, which was not lent
      by    /nix/store/8rdiqrjgwyd4zr3wkvl80g5blq9prym5-xz-5.6.1
      to    /nix/store/1az7ggaps0l6j13gvg45ryj8k14lbd7q-libc-2.40
      owner /nix/store/1az7ggaps0l6j13gvg45ryj8k14lbd7q-libc-2.40
      then  call unwound, error returned to /nix/store/8rdiqrjgwyd4zr3wkvl80g5blq9prym5-xz-5.6.1
systemd: STOPPING=1
```

| Scenario             | What boots                                                     |
| -------------------- | -------------------------------------------------------------- |
| `nix run`            | Backdoored liblzma, one store path per library. Seven denials. |
| `nix run .#pwned`    | Backdoored liblzma, one store path for everything. Root shell. |
| `nix run .#clean`    | Clean liblzma, one store path per library. Nothing denied.     |
| `nix run .#farm`     | The smallest closure: a program and one library. Prints `moo`. |
| `nix run .#tampered` | The first closure with one byte of libcrypto flipped. Refused. |
| `nix run .#probe`    | Tests of the rules no working program trips over.              |
| `nix run .#audit`    | Prints what each store path references, imports and exports.   |
| `nix run .#serve`    | Serves the site and its playground at `http://localhost:8000`. |

The first run builds a patched binutils, which takes a few minutes.

If the demo is too much at once, start with `farm`. It is a program that calls
one function in one library, and [the site](https://fzakaria.github.io/xnix/#example)
walks through it both ways: as an ordinary RISC-V ELF, which
`nix build .#farm-elf` produces for `readelf` to look at, and as an Xnix image.

## The instructions

| Instruction        | What it does                                                                    |
| ------------------ | ------------------------------------------------------------------------------- |
| `xcall n`          | Call import `n` of the running store path. Return to the next instruction.      |
| `xtail n`          | The same, returning to `ra`. An import stub is this one instruction.            |
| `xret`             | Return to the calling store path.                                               |
| `xlend rs1, rs2`   | Lend `rs2` bytes at `rs1` to the next callee, read-only, until it returns.      |
| `xlendw rs1, rs2`  | The same, writable.                                                             |
| `xcheck rs1, rs2`  | Stop the call unless the caller lent `rs2` bytes at `rs1`.                      |
| `xcheckw rs1, rs2` | The same, for bytes lent writable.                                              |
| `xentry`           | Where an `xcall` may land. The code runs as its own store path. A HINT.         |
| `xshare`           | Where an `xcall` may land. The code runs as its caller, on the caller's memory. |

The two hints are `slti x0, x0, 0x649` and `slti x0, x0, 0x64a`, which a core
without Xnix executes as no-ops.

The patched `objdump` prints them:

```
00000000000001dc <__xexport_main>:
 1dc:	64902013          	xentry
 1e0:	00000097          	auipc	ra,0x0
 1e4:	018080e7          	jalr	24(ra) # 1f8 <main>
 1e8:	0000002b          	xret

00000000000001ec <crypto_verify>:
 1ec:	0000008b          	xtail	0

00000000000001f0 <sd_notify>:
 1f0:	0000108b          	xtail	1
```

[docs/spec.md](docs/spec.md) has the encodings and the exact semantics.

## How it works

1. **A store path is built into an image.** `clang` compiles C to assembly and
   the patched GNU `as` assembles it. `xnix-ld` reads the images of the store
   path's references, which already exist, and writes the image header: the
   SHA-256 of each reference, each imported symbol as (slot, offset), and the
   exports. Nothing is left for load time, so the image is never patched.
2. **The image is the store path.** It is the only file in the derivation's
   `out` output and its header contains the store path of each reference, so
   `nix-store --query --references` prints the same list the CPU enforces.
3. **A closure is packed and booted.** The monitor measures every image,
   refuses the closure if a reference names a hash it does not contain, and
   starts the root in user mode.
4. **Xnix instructions trap.** A stock core has never heard of them. The
   monitor decodes the instruction and does what the specification says: for
   `xcall`, look up the import, check the target is an `xentry` or an
   `xshare`, save the return address and the callee-saved registers on a
   stack user mode cannot see, zero those registers and the stack the caller
   is done with, reprogram PMP for the callee, and resume there.
5. **Everything else that traps is a fault.** The monitor says who tried what
   and whose memory it was, unwinds the call, and hands the caller an error.

Two machines run this. QEMU's `virt` machine is the reference. `emu/` is an
RV64IM interpreter small enough to compile to 7 KB of WebAssembly, and the
test suite requires its console output to match QEMU's byte for byte.

## Building a store path

A store path lists its sources, what it exports, and what it references.
The position of a reference in the list is its slot.

```nix
libsystemd = mkStorePath {
  name = "systemd-255";
  srcs = [ ./demo/libsystemd/sd.c ];
  references = [ libc liblzma ];
  # libc's shared code may run as libsystemd. liblzma's may not.
  trusts = [ libc ];
  exports = [ "sd_notify" ];
  headers = [ ./demo/libsystemd/sd.h ];
};

libc = mkStorePath {
  name = "libc-2.40";
  srcs = [ ./demo/libc/libc.c ];
  references = [ kernel ];
  exports = [ "write_out" "run_shell" "last_errno" ];
  # memcpy keeps no state, so it runs as whoever calls it.
  sharedExports = [ "memcpy" ];
  headers = [ ./demo/libc/libc.h ];
};
```

C code calls across store paths with an ordinary function call. A pointer
takes two more lines, one on each side. The caller lends the bytes, because
the callee cannot read the caller's memory otherwise. The callee checks that
the bytes were lent, because the pointer is a number the caller chose and
could be the address of the callee's own data:

```c
long sd_notify(const char *state, unsigned long len) {
  xcheck(state, len);                  /* sshd lent this to libsystemd */
  xlend(state, len);                   /* libsystemd lends it on */
  long crc = lzma_crc32(state, len);
  ...
}
```

## Development

```console
$ nix flake check    # boot every scenario on QEMU and on the emulator
$ nix build .#site   # build the site
$ nix fmt            # format C, Python, JS, HTML, CSS, Markdown, and Nix
$ nix develop        # a shell with the patched binutils, clang, QEMU and xnix-ld
```

| Directory  | Contents                                                             |
| ---------- | -------------------------------------------------------------------- |
| `patches/` | The binutils patch that adds the mnemonics                           |
| `include/` | Instruction encodings, the image format, and `xnix.h` for C programs |
| `monitor/` | The machine-mode monitor                                             |
| `tools/`   | `xnix-ld`, and the scripts behind the site and the measurements      |
| `emu/`     | The small RV64 machine                                               |
| `demo/`    | The toy `sshd` and its libraries                                     |
| `site/`    | The site and playground                                              |
| `nix/`     | The builders                                                         |

## Status

This is a prototype of an idea, and the limits are written down in
[docs/spec.md](docs/spec.md#the-prototype) and
[docs/design.md](docs/design.md#open-problems). The short version: the
monitor is not hardened, lending and checking a range per pointer is a
stand-in for real capabilities and has to be written by hand, and
trap-and-emulate costs about 1,900 instructions per call.

## Credits

The idea continues my dissertation,
[Exploiting Stability in Software Systems](https://escholarship.org/uc/item/5cd970wn).
The compartment model owes most to [CHERI](https://www.cl.cam.ac.uk/research/security/ctsrd/cheri/)
and [CHERIoT](https://cheriot.org), and
[library-based compartmentalisation in CheriBSD](https://www.cl.cam.ac.uk/research/security/ctsrd/pdfs/202306-plarch-library-based-compartmentalisation.pdf)
is the nearest prior work. [docs/design.md](docs/design.md#prior-art) has the
full list.

RISC-V is a trademark of RISC-V International. This project is not affiliated
with RISC-V International or the NixOS Foundation.

## License

MIT. See [LICENSE](LICENSE).
