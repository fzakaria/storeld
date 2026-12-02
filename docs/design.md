# Design notes

[spec.md](spec.md) says what Xnix does. This file says where the idea comes
from, which choices were made and why, what the prototype costs, what it
does not solve, and who got to which part of this first.

## Where this comes from

My dissertation, [Exploiting Stability in Software Systems][dissertation],
starts from one observation: a managed system changes at _management
times_, when something is installed or upgraded, and is fixed during the
_execution epochs_ in between. Dynamic linking ignores that. Every time a
program starts, the dynamic linker searches for each library and looks up
each symbol by name, as if the answer might have changed since the last
run.

The projects in the dissertation each move a piece of that work to management time.
[Shrinkwrap][shrinkwrap] fixes the library search by writing absolute paths
into the binary. [MatR][matr] fixes symbol lookup: it computes the mapping
from every relocation to the library that satisfies it once per epoch and
reuses the result, which is 2.19 times faster than dynamic linking on
average across Clang, LibreOffice and Pynamic, and lets you inspect the
mapping without running the program.

Nix is the limit case. A store path never changes, so its epoch never ends.
Everything a loader could want to know about how one store path uses
another is known when the first is built.

Shrinkwrap and MatR hand that knowledge to the dynamic linker. Xnix hands
it to the CPU, and once the CPU has it, the knowledge is good for more than
speed: the same table that says where `inflate` is also says that this
store path may call zlib and may not call OpenSSL.

## What a call looks like today, and why that matters

A call from one shared object to another goes through two things the
dynamic linker prepares: a stub in the procedure linkage table, and a
pointer in the global offset table that the stub jumps through. The
pointer is written at startup or on first use, so the table is writable for
at least part of the process's life.

That writable pointer is what the [xz backdoor][xz-freund] used. The
malicious code got its first instruction in through an IFUNC resolver in
liblzma, which runs while the dynamic linker is still binding symbols. It
installed an audit hook in the dynamic linker, waited to be told that
`RSA_public_decrypt` was being bound for sshd, and overwrote that entry
with the address of its own function. sshd never called liblzma for
anything to do with keys. liblzma was only in the process because some
distributions patch sshd to link libsystemd, and libsystemd links liblzma.

Two properties of a process made that work. Every library in an address
space can write every other library's linkage. And nothing at run time
knows that liblzma has no business with libcrypto, although the package
manager knew it at build time.

## The choices

### The pair goes in a table, not in the instruction

The first sketch of this idea put the slot and the offset in the
instruction: `xcall slot, offset`. A 32-bit instruction has 25 bits to
spare, which is not enough for a useful slot number and a useful offset
together, so that design needs a 48-bit encoding.

Xnix puts the pair in the import table and the table's index in the
instruction. The table is part of the image's read-only, hashed bytes, so
this is still a constant fixed at build time. It costs one load that the
inline form would not, the same load a GOT costs today, and a core can
cache the resolved target. In exchange:

- The instruction is 32 bits and fits a standard format.
- Everything a store path can call is listed in one place that a tool can
  read without disassembling anything. `xnix-ld audit` is that tool.
- Bytes in an image that happen to decode as `xcall` can only name the
  image's own imports. There is no way to encode a call to somewhere else.

This is the import-by-ordinal of Windows DLLs, and close to Windows'
[bound imports][pe-bound], which store the resolved address in
the file and check a timestamp at load to see if it went stale. A hash
cannot go stale.

### A reference is the hash of an image, not of a store path

Two hashes describe the libcrypto that sshd uses, and Xnix checks one of
them.

The first is the hash in the store path,
`/nix/store/<hash>-openssl-3.3.0`. Nixpkgs is input-addressed, so that
hash is computed from the recipe before anything is built. It says what was asked for and nothing about the bytes
that came out. Xnix never checks it.

The second is the SHA-256 of the image file. `xnix-ld` computes it from
the libcrypto image that sshd is linked against and writes it into sshd's
header, and the monitor computes it again from the bytes it loads. A slot
resolves only if the two agree. The store path is in the header as well,
next to the hash, so that Nix's reference scanner finds it and a person
can read it.

The image hash is the one an offset can be trusted against. An import's
offset is right for one arrangement of bytes, so a callee with other bytes
has to be refused whether or not anybody tampered with it.

The consequence is that Xnix is stricter than the store it is built on.
Two builders can run one recipe and get different bytes. Nix gives both
results the same store path. Xnix gives them different identities, and an
sshd linked against one refuses the other. A closure therefore has to come
from one builder, or from builds that reproduce bit for bit, or from
[content-addressed derivations][ca], where the store path is itself
derived from the output and the mismatch cannot be expressed.

Content addressing would bring the two hashes into agreement, not make
them equal. Nix hashes the serialisation of a whole output, with the
output's references to itself masked. Xnix hashes one file. They would
identify the same thing, and the header would still carry both.

### Exports are marked in the code

An import's offset has to land on an `xentry` or an `xshare`. The
alternative was an export table the CPU checks the offset against. A marker
instruction needs no lookup, and RISC-V already works this way for indirect
branches: [Zicfilp's `lpad`][zicfilp] is a HINT (`auipc x0`) that a branch
has to land on. The two markers are `slti x0, x0, 0x649` and
`slti x0, x0, 0x64a`, from the HINT space reserved for custom use, so an
export costs a core without Xnix nothing.

Which marker an export starts with says how its code runs.
[What the rules guarantee](#what-the-rules-guarantee-and-what-they-leave-to-the-callee)
says why there are two.

### The CPU keeps the return address

`xcall` does not write `ra` for the callee to return through. It pushes the
return address on a stack only the CPU can reach, with the callee-saved
registers. `xret` pops it. A callee therefore cannot return into the middle
of its caller, and cannot return with `s0` pointing somewhere useful to an
attacker.

This is what the switcher does in [CHERIoT][cheriot-book], in about 500
instructions of trusted assembly. Saving 15 registers is the expensive part
of the instruction, and it is the price of not trusting the callee to
follow the calling convention.

### Memory: ownership, a stack window, and lends

Confining calls is not enough. The xz payload did its damage with a store,
not a call. So an image may touch its own pages and the stack below its
caller, and nothing else.

That rule alone makes C unusable, because C passes pointers. `write(buf,
len)` is a request for the callee to read the caller's memory. `xlend` is
how the caller says yes: it names a range, the range becomes accessible to
the next callee, and the access ends when that call returns. Because the
lend ends, a callee cannot keep a pointer and use it later.

Lends are a stand-in. A range per pointer argument works for buffers and
strings. It does not work for a struct that contains pointers to other
structs, and it puts a cap on the number of pointers per call. The real
answer to "this pointer carries the right to use what it points at" is a
capability. The next section is about the architecture that has them.

### Xnix is not built on CHERI, and a real one would be

[CHERI][cheri] is a capability architecture from the University of
Cambridge and SRI International, begun in 2010. It has been implemented
on MIPS, on Arm in the Morello boards, and on RISC-V, where it is being
standardised as [RVY][rvy]. In December 2026 that specification is frozen
and not ratified.

On a CHERI core a pointer is 128 bits: an address, bounds, and
permissions. Each one has a tag bit kept outside addressable memory, and
the core clears the tag when the pointer's bytes are written as ordinary
data. Code can narrow the bounds of a pointer it holds. It cannot widen
them, and it cannot make a pointer out of an integer.

CHERI and Xnix answer different questions. CHERI says how the right to
touch memory is carried: in the pointer. Xnix says where the boundaries
between compartments are and which calls may cross them: where Nix put
them. [Compartments on CHERI][cheri-compartment] still need somebody to
supply that second answer, and the systems under [prior art](#prior-art)
take it from the dynamic linker or from a firmware build.

On RVY, passing a pointer would be the lend, and a pointer the caller made
could not reach the callee's data. `xlend`, `xlendw`, `xcheck`, `xcheckw`,
the limit on lends per call and the pending-lend state would go. The import
table, the two landing pads, the trusted stack and the kernel as a store
path would stay.

The prototype does not do that, for two reasons. The claim it exists to
test is that a package manager's graph can be the source of the
boundaries, and that claim does not depend on how memory rights are
represented. And the test is cheap as it stands: one assembler patch,
stock QEMU, and an interpreter small enough to ship in a web page. A
CHERI version needs a CHERI compiler and emulator, pointers of 16 bytes,
and a new ABI for every package in a closure.

The range rule that stands in for capabilities leaves work to the callee
that CHERI does not. The next section says what.

There is one place where Xnix may give something back. A tag is not part
of a file, so a CHERI program cannot be stored with its pointers already
made. Its loader derives every pointer the program was linked with before
`main` runs, which is the startup work that stable linking set out to
remove. An import table of slots and offsets that the core resolves when a
call is made needs none of that for calls between store paths. This is an
argument, not a measurement, and I have not checked whether the CHERI
literature already makes it.

### What the rules guarantee, and what they leave to the callee

The rules are about what a store path does itself. A store path transfers
control only to the exports of its references and back to its caller. It
makes a system call only if it references the kernel. It reads and writes
its own image, the stack window and what it was lent. Those hold whatever
code is in the store path, and they are what stops the five attempts in
the demo.

The rules say nothing about what a store path does because another one
asked. Version 0.1 left three ways for that to go wrong, and version 0.2
is the answer to them.

**Leftovers.** A callee could read what earlier code left on the stack,
because everything below the caller's `sp` is in its window, and what the
caller left in the callee-saved registers. Now `xcall` zeroes the stack
the caller is finished with and `xret` zeroes the stack the callee used.
The callee-saved registers were already saved for the return, so `xcall`
zeroes them too. [CHERIoT][cheriot-book]'s switcher does the same, with a
register that tracks how deep the stack went.

**A callee aimed at itself.** Give libc an exported `memcpy`. liblzma
calls it with a destination inside libc's writable data, and libc does the
store, because libc may write there. libc references the kernel, so a
store path that can corrupt libc has a route to a system call it was never
given, through an import nobody would look at twice.

`memcpy` keeps no state, and code that keeps no state has no reason to run
as libc. An export that starts with `xshare` runs as whoever called it:
the caller's memory, the callee's read-only bytes, none of the callee's
data. Aimed at libc's data, it faults, because liblzma cannot write
there. CHERIoT calls these shared libraries and tells them apart from
compartments. Shared code cannot make an `xcall`, since its operands index
a table that belongs to an image other than the one running.

The decision runs both ways. The callee decides which of its exports are
shared, by which marker it puts there. The caller decides whether to let
that code run as itself, and `xnix-ld` refuses the import unless the
store path lists the reference in `trusts`. A liblzma release that turned
`lzma_crc32` into shared code, to run as libsystemd, would stop
libsystemd's build.

**A callee that does keep state.** `write_out` has to run as libc, because
only libc references the kernel. It takes a pointer and hands it to the
kernel, and the kernel checks the buffer against the image that made the
system call, which is libc. In version 0.1, `write_out` called with an
address inside libc printed libc's memory. libcrypto had it worse:
`crypto_verify` called with the address of the key on file, as the key to
verify, compared a key with itself and said yes.

`xcheck` faults unless a range was lent for the current call. An entry
that uses a pointer argument checks it first. This is what a kernel does
with every pointer a system call hands it, made one instruction.

### What is still the callee's job

The first two fixes are the hardware's. The third is a tool, and using it
is up to whoever writes the callee. Four things remain a porting duty, and
they are the cost of doing this without capabilities:

- An entry that forgets `xcheck` is a hole. A C library was written to
  trust its caller, and porting one means finding every export that takes
  a pointer. On CHERI none of this is needed, because a pointer made by
  liblzma cannot carry the right to touch libc's data.
- A callee can return an address inside its caller. No instruction helps
  here: the caller knows what it lent and has to compare.
- Argument registers the caller did not set still hold what the caller
  had in them. The hardware does not know how many arguments a function
  takes.
- Shared code is trusted with everything its caller has. Marking a
  function shared when it keeps state does no harm, because it will fault
  on its own data. Trusting a reference that should not be trusted does.

### The kernel is a store path

`ecall` is ambient: any code that can execute can make any system call.
[OpenBSD][pinsyscalls] removed that by letting the kernel accept system
calls only from the addresses in libc that are supposed to make them.

Xnix gets the same result from the rule it already has. The system call
interface is an image whose exports are system call numbers. libc
references it. A store path that does not reference it has no import that
names a system call. `ecall` itself is always a fault.

A side effect is that the import table of a store path lists exactly which
system calls it can make. That is a seccomp filter nobody had to write.

### A fault ends a call, not the program

When a store path faults, its caller gets an error return. This is the
least the CPU can do and it is often what you want: libsystemd can live
without a checksum. Whether the caller should keep trusting a library that
just tried to read its memory is a policy question for software.

## What it costs

### The prototype

The prototype emulates each instruction in machine mode. These are counts
of machine-mode instructions executed per emulated instruction, taken from
the emulator in `emu/` running the `clean` scenario:

| Instruction      | Machine-mode instructions |
| ---------------- | ------------------------- |
| `xtail` (a call) | about 1,050               |
| `xret`           | about 870                 |
| `xtail` (shared) | about 900                 |
| `xret` (shared)  | about 770                 |
| `xlend`          | about 220                 |
| `xcheck`         | about 185                 |

A PLT call is three instructions and a load. So the prototype is the
slowest implementation there could be, and it is not evidence about speed.
Most of the count is the trap itself and rewriting sixteen PMP registers.
Zeroing the stack is about 200 of a call's instructions and 100 of a
return's, for the 512 bytes the prototype hands out at a time.

### What silicon would pay

A call would cost a table lookup that a small cache can hide, about the way
a TLB hides a page table walk, plus fifteen register writes to the trusted
stack and a change of protection domain. That is more than a function call
and less than a system call. [Donky][donky] measured domain switches on a
RISC-V core at 16 to 116 times faster than a process context switch, with a
design that also keeps the switch in user mode.

### What startup would save

What Xnix removes is the work the dynamic linker does before `main`. For
real programs on a NixOS laptop, this is how many relocations are bound by
looking a symbol up by name, against how many store paths the process is
made of, which is all a loader for Xnix images has to resolve:

| Program               | Relocations bound by name | Store paths |
| --------------------- | ------------------------- | ----------- |
| `git`                 | 509                       | 6           |
| `sshd`                | 906                       | 7           |
| `curl`                | 4,603                     | 16          |
| `python3`             | 5,296                     | 3           |
| Firefox's `libxul.so` | 31,071                    | 56          |
| `nix`                 | 39,823                    | 59          |
| `clang`               | 48,075                    | 10          |
| `qemu-system-riscv64` | 56,111                    | 124         |

Counts are from `readelf --relocs` over the program and everything `ldd`
lists, taken on 2026-12-01 by
[tools/measure-linkage.py](../tools/measure-linkage.py). The rows are in
[measurements/relocations.csv](measurements/relocations.csv).

### What the graph would confine

The same programs, the other way round. Every library in a process can
reach every other today. Under Xnix a store path reaches its references:

| Program               | Store paths in the process | A typical one references | And can reach |
| --------------------- | -------------------------- | ------------------------ | ------------- |
| `sshd`                | 7                          | 1                        | 1             |
| `curl`                | 16                         | 1                        | 3             |
| `nix`                 | 59                         | 2                        | 4             |
| `qemu-system-riscv64` | 124                        | 2                        | 5             |

"Typical" is the median, from `nix-store --query --references` restricted
to the store paths in the process. Every store path is in
[measurements/reach.csv](measurements/reach.csv).

## What the demo does not show

**A declared import is allowed.** The backdoored liblzma in the demo
references libc, and libc exports `run_shell`. If the payload imported it,
the call would go through. What Xnix changes is that the import would be in
liblzma's import table, where `xnix-ld audit` prints it and a diff between
two releases shows it. The real backdoor reached `system()` by parsing ELF
structures at run time so that no such record existed.

**Everybody references libc.** One store path holding `memcpy` and
`execve` is too coarse. Shared code takes `memcpy` out of the question,
since it no longer runs as libc. For the rest, either libc is split, or
imports get a policy: which symbols of a reference a store path may
import, checked when the image is built or loaded.

**Data in a lend is not checked.** A callee can write anything into a
buffer it was lent for writing. Xnix confines where a store path can
reach, not what it says.

## Prior art

Xnix is a combination. Each part exists somewhere.

**Compartments from linkage.** The nearest work is [library-based
compartmentalisation in CheriBSD][c18n], which "treats each dynamic
library used by a program as a separate compartment", with a run-time
linker that interposes on calls between them. [CompartOS][compartos] does
linkage-based compartments for embedded systems on CHERI.
[CHERIoT][cheriot-book] has compartments with import and export tables
resolved at link time, a switcher with a trusted stack, a distinction
between compartments and shared libraries that Xnix copies, and
[`cheriot-audit`][cheriot-audit], which checks a linker-emitted report of
who imports what against a policy. The [SoK on software
compartmentalization][sok] covers 211 research systems.

**In-process isolation without capabilities.** [ERIM][erim] and
[Donky][donky] switch memory protection domains from user mode, with
protection keys on x86 and with a RISC-V extension.

**Gates.** A fixed set of entry points into more privileged code is what a
[Multics gate][multics] was and what an x86 call gate is.

**Linking ahead of time.** [prelink][prelink] wrote resolved addresses into
binaries and was dropped because it fought address space randomisation and
went stale on every update. Windows [bound imports][pe-bound] do the same
with a timestamp check.

**Running only measured code.** Apple's kernel [checks pages of signed
code against per-page hashes][apple-cs] as they are faulted in.
[fs-verity][fs-verity] keeps a hash tree per file and checks reads against
it, and the [IPE][ipe] security module, in Linux since 6.12, can require
that executed files come from such a source.

**Restricting where system calls come from.** OpenBSD's
[`pinsyscalls`][pinsyscalls].

What I have not found is anyone taking the boundaries, the allowed edges
and the identities from a package manager's graph. Compartmentalisation
needs someone to decide where the walls go, and that has been the manual
part. Nix decided already, for every package, for a different reason.

## Open problems

**Pointers inside lent data.** See the choice above. Needs capabilities.

**Checks by hand.** `xcheck` has to be written into every entry that takes
a pointer, and nothing fails when one is missing. A linker that knew each
export's signature could put the checks in the export's thunk. See
[what is still the callee's job](#what-is-still-the-callees-job).

**Callbacks from shared code.** Shared code cannot make an `xcall`, and a
function it calls back into cannot either, so `qsort` with a comparator
that crosses a store path does not work.

**Callbacks.** `qsort` calls back into its caller, which is a call against
the direction of the reference. A caller needs to be able to lend an entry
point for the length of a call, the way it lends memory.

**Imported data.** `errno`, `stdout` and `environ` are symbols that name
data in another library. Xnix has function imports only, so these become
accessor functions, as `errno` already is.

**Interpreters.** A Python script references store paths as text, and the
interpreter that runs it is one store path with the union of every
script's needs. Nix's graph is right, and the unit of execution does not
line up with it.

**Nothing is decided at run time.** Every call between store paths is a
row in a table written when the caller was built. `dlopen` picks a library
by a string, and there is no row for a string. `LD_PRELOAD` and symbol
interposition are gone for the same reason, and a patched library cannot be
swapped in under a program without rebuilding the program. The prototype
has none of them. Opening a library that is among the caller's references
could be made to work, with an instruction that takes its slot and offset
from registers and still lands on an `xentry`. A plugin found at run time
could not, short of treating the plugin as a new root.

**Code made at run time.** A JIT writes code that has no hash.

**Everything a real ABI has.** Threads, signals, `setjmp`, C++ exceptions
that unwind across a store path boundary.

**Input-addressed store paths.** A closure assembled from more than one
builder can be refused though nothing is wrong with it. See [the choice
above](#a-reference-is-the-hash-of-an-image-not-of-a-store-path).

**Paging.** The prototype measures whole images on a machine without
virtual memory. A real kernel would map pages on demand and needs a hash
tree per image to check them as they arrive.

[dissertation]: https://escholarship.org/uc/item/5cd970wn
[shrinkwrap]: https://arxiv.org/abs/2211.05118
[matr]: https://arxiv.org/abs/2501.06716
[xz-freund]: https://www.openwall.com/lists/oss-security/2024/03/29/4
[pe-bound]: https://devblogs.microsoft.com/oldnewthing/20100318-00/?p=14563
[zicfilp]: https://docs.riscv.org/reference/isa/v20260120/unpriv/unpriv-cfi.html
[cheriot-book]: https://cheriot.org/book/concepts.html
[cheriot-audit]: https://cheriot.org/book/audit.html
[cheri]: https://www.cl.cam.ac.uk/research/security/ctsrd/cheri/
[rvy]: https://github.com/riscv/riscv-cheri
[cheri-compartment]: https://www.cl.cam.ac.uk/research/security/ctsrd/pdfs/201505-oakland2015-cheri-compartmentalization.pdf
[pinsyscalls]: https://man.openbsd.org/pinsyscalls.2
[donky]: https://www.usenix.org/conference/usenixsecurity20/presentation/schrammel
[erim]: https://www.usenix.org/conference/usenixsecurity19/presentation/vahldiek-oberwagner
[c18n]: https://www.cl.cam.ac.uk/research/security/ctsrd/pdfs/202306-plarch-library-based-compartmentalisation.pdf
[compartos]: https://arxiv.org/abs/2206.02852
[sok]: https://arxiv.org/abs/2410.08434
[multics]: https://multicians.org/mgg.html
[prelink]: https://lwn.net/Articles/341244/
[apple-cs]: https://developer.apple.com/documentation/technotes/tn3126-inside-code-signing-hashes
[fs-verity]: https://docs.kernel.org/filesystems/fsverity.html
[ipe]: https://docs.kernel.org/admin-guide/LSM/ipe.html
[ca]: https://fzakaria.com/2025/03/08/demystifying-nix-s-intensional-model
