# Xnix 0.2

Xnix is a non-standard RISC-V extension. It makes the unit of linking and
the unit of protection the same thing: a store path, as Nix defines one.

This document says what the instructions do. [design.md](design.md) says why
they are shaped this way, what they cost, and what came before them.

The extension is named by RISC-V's rule for non-standard extensions, an `X`
followed by a name, and is written `rv64im_xnix` in an ISA string. The
patched assembler accepts `-march=rv64im_xnix` and `.option arch, +xnix`.

## Terms

Store path
: A directory under `/nix/store`, the output of one build. Xnix cares about
one file in it, the image.

Image
: One store path as the CPU sees a store path: a flat, position-independent
memory image. The first part is read and executed, the rest is read and
written, and no byte of it is patched when it is loaded. The format is in
[include/xnix/image.h](../include/xnix/image.h).

Identity
: The SHA-256 of an image's bytes.

Reference
: The identity of another image, stored in an image's header. The references
of an image are numbered from zero, and the number is the reference's
_slot_. These are the same references `nix-store --query --references`
prints, because the image header contains the store path of each one and
Nix finds references by scanning for them.

Import
: A callee, as a pair: a slot and an offset into the image in that slot. An
image's imports are numbered from zero. Both numbers are fixed when the
image is built, because the image in the slot is fixed.

Export
: An offset in an image that holds an `xentry` or an `xshare` instruction.
The first is an _entry_: its code runs as the image it is in. The second is
_shared code_: its code runs as whichever image called it.

Closure
: An image and everything reachable from it through references. The image a
closure starts from is its _root_.

Kernel
: The system call interface, presented as an image. Its exports are system
call numbers.

## State

A hart with Xnix has five pieces of state that user mode cannot read or
write.

| State         | Holds                                                                                                                    |
| ------------- | ------------------------------------------------------------------------------------------------------------------------ |
| Store table   | For each loaded image: its identity, its base address, its sizes, and for each slot the store table entry the slot names |
| Current       | The store table entry of the image whose code is running                                                                 |
| Trusted stack | One frame per call in progress between store paths                                                                       |
| Pending lends | Ranges queued by `xlend` and `xlendw` for the next call                                                                  |
| Stack mark    | The lowest stack address written since the stack was last zeroed                                                         |

A frame of the trusted stack holds the caller's store table entry, the
return address, the caller's `sp`, `gp`, `tp` and `s0` to `s11`, the top of
the caller's stack window, and the lends the caller made for this call. A
frame for shared code also holds the image the code belongs to.

In silicon the store table would be a structure in memory that supervisor
mode points a CSR at, as it points `satp` at a page table, with a small
cache in front of it. The prototype keeps all five pieces as variables of a
machine-mode monitor. This document specifies behaviour, and either
implementation satisfies it.

## Instructions

All seven instructions are 32 bits wide. `xcall` and `xtail` use the
`custom-0` major opcode (`0001011`), and the other five use `custom-1`
(`0101011`).

| Instruction        | 31..25    | 24..20  | 19..15  | 14..12 | 11..7   | 6..0      |
| ------------------ | --------- | ------- | ------- | ------ | ------- | --------- |
| `xcall n`          | n[19:13]  | n[12:8] | n[7:3]  | n[2:0] | `00000` | `0001011` |
| `xtail n`          | n[19:13]  | n[12:8] | n[7:3]  | n[2:0] | `00001` | `0001011` |
| `xret`             | `0000000` | `00000` | `00000` | `000`  | `00000` | `0101011` |
| `xlend rs1, rs2`   | `0000000` | rs2     | rs1     | `001`  | `00000` | `0101011` |
| `xlendw rs1, rs2`  | `0000001` | rs2     | rs1     | `001`  | `00000` | `0101011` |
| `xcheck rs1, rs2`  | `0000000` | rs2     | rs1     | `010`  | `00000` | `0101011` |
| `xcheckw rs1, rs2` | `0000001` | rs2     | rs1     | `010`  | `00000` | `0101011` |

`xentry` and `xshare` are not new encodings. They are the HINTs
`slti x0, x0, 0x649` (`0x64902013`) and `slti x0, x0, 0x64a`
(`0x64a02013`), in the part of the HINT space the unprivileged
specification designates for custom use. A hart without Xnix executes them
as no-ops.

### xcall n, xtail n

Call import `n` of the current image.

```
if shared code is running:               fault(call from shared code)
if n >= current.import_count:            fault(import out of range)
import = current.imports[n]
callee = current.slots[import.slot]

if callee is the kernel:
    system_call(import.offset)           # see "System calls"
    pending_lends = {}
    pc = return address
    done

target = callee.base + import.offset
pad = the instruction at target
if pad is neither xentry nor xshare:     fault(not an entry)
if the trusted stack is full:            fault(call depth)

if pad is xshare:                        # see "Shared code"
    push frame { caller = current, return_pc, sp, gp, tp, s0..s11,
                 code = callee }
    pending_lends = {}
    gp, tp, s0..s11 = 0;  t0..t6 = 0;  ra = 0
    pc = target
    done

if sp is not in the caller's stack window:   fault(stack)
zero the stack from the stack mark up to sp
stack mark = sp

push frame {
    caller        = current
    return_pc     = return address
    sp, gp, tp, s0..s11
    stack_top     = top of the caller's stack window
    lends         = pending_lends
}
pending_lends = {}

gp, tp, s0..s11 = 0;  t0..t6 = 0;  ra = 0
stack window = everything below sp
current = callee
pc = target
```

The return address is `pc + 4` for `xcall` and the value of `ra` for
`xtail`. `xtail` exists so that an import stub can be a single instruction:
a C compiler that knows nothing about Xnix emits `call memcpy`, the linker
points that call at a stub named `memcpy`, and the stub is `xtail n`.

`a0` to `a7` pass through unchanged. They are the arguments. A caller that
uses fewer than eight leaves whatever it had in the rest, and the callee
can read that.

The callee starts with nothing else of the caller's except what was lent.
The registers a callee would have to preserve are saved in the frame and
zeroed. The stack below `sp` is the callee's to use, and the part of it
that anyone wrote is zeroed first: it held the caller's dead frames.

### xret

Return from the image that the last `xcall` or `xtail` entered.

```
if the trusted stack is empty:    the root has returned; the machine stops
pop frame
if the frame is not for shared code:
    zero the stack from the stack mark up to frame.sp
    stack mark = frame.sp
    stack window = frame.stack_top
sp, gp, tp, s0..s11 = frame's
t0..t6 = 0;  a2..a7 = 0;  ra = 0
pending_lends = {}
current = frame.caller
pc = frame.return_pc
```

`a0` and `a1` pass through unchanged. They are the result.

The callee never holds the return address, and the caller's callee-saved
registers are restored from the frame, whatever the callee left in them. A
callee cannot return anywhere but to its caller, and cannot hand its caller
registers the calling convention says are preserved with anything else in
them.

### xlend rs1, rs2 and xlendw rs1, rs2

Queue the range of `rs2` bytes starting at address `rs1` to be lent to the
callee of the next `xcall` or `xtail`: read-only for `xlend`, read and
write for `xlendw`.

```
if too many lends are pending:                               fault(lend count)
if current may not access [rs1, rs1 + rs2) that way:         fault(lend)
append the range to pending_lends
```

A lend lasts until the call it was made for returns. An image can lend
memory it borrowed, with no more access than it was given.

### xcheck rs1, rs2 and xcheckw rs1, rs2

Fault unless the range of `rs2` bytes starting at address `rs1` lies
inside one range that was lent for the current call: lent at all for
`xcheck`, lent for writing for `xcheckw`. A range of no bytes passes.

```
if rs2 == 0:                                                 done
if no lend of the current call covers [rs1, rs1 + rs2):      fault(not lent)
```

The memory rule lets an image touch its own data and what it was lent, and
cannot tell which of the two a given pointer was meant to be. A caller that
passes the address of the callee's own data, where the callee expected a
pointer to the caller's, gets the callee to read or write that data for it.
`xcheck` is how a callee refuses. An entry that uses a pointer argument
checks it first.

The fault ends the callee's call, as any fault does. The caller that passed
the pointer finds `-1` in `a0`.

### xentry and xshare

Neither has an effect when executed. Their meaning is in `xcall`: an import
has to land on one of them, and which one decides what the call does.

## Shared code

A call that lands on `xshare` does not change the current image. The code
at the target belongs to the callee, and runs as the caller:

- with the caller's memory rights, including the lends the caller holds,
- on the caller's stack, with the stack window unchanged,
- able to read and execute the callee's read-only part,
- unable to read or write the callee's writable part.

Shared code is for functions that keep no state, such as `memcpy`. It needs
no lend, because the pointers it is given are ones the caller can already
use. It cannot be aimed at its own image's data, because it cannot reach
that data.

While shared code runs, `xcall` and `xtail` fault. An operand in shared code
indexes the import table of the image the code came from, and the image
that is running is a different one. `xret` returns to the caller and
restores its registers, as it does for any call.

Running another image's code with one's own rights is a decision to trust
that code. The linker makes an image say so: `xnix-ld` refuses to import a
shared export from a reference the store path has not named as trusted.
Because a reference is a hash, an export that is an entry when the importer
is built cannot become shared code later.

## Memory

While an image is current, user mode may:

- execute and read the image's read-only part,
- read and write the image's writable part,
- read and write the stack below the `sp` its caller had at the call,
- read, or read and write, each range lent for the current call.

Every other access raises an access fault, as it would under PMP or a page
table. In particular an image cannot execute any other image's code by
jumping to it. The only way to another image is `xcall`.

The stack below the caller's `sp` reads as zero when an image is entered.
`xcall` zeroes what the caller wrote there, and `xret` zeroes what the
callee wrote. The stack mark makes that cost in proportion to the stack
that was used, and not to the size of the stack.

## System calls

`ecall` from user mode is always a fault.

A system call is an import whose slot names the kernel. The import's offset
is the system call number, arguments are in `a0` to `a7`, and the result is
in `a0`. The current image does not change. The kernel acts on the
authority of the image that made the call: a buffer argument has to be
memory that image may access. An image that passes a system call a pointer
it was itself handed checks the pointer first, with `xcheck`.

An image whose references do not include the kernel has no import that
names a system call and so cannot make one.

## Faults

A fault is any of: a memory access the current image may not make, an
`ecall`, an instruction that is neither standard nor Xnix, and the fault
cases in the pseudocode above.

A fault ends the call it happened in. The frame is popped as `xret` would
pop it, and the caller resumes with `a0 = -1` and the fault's number in
`a1`. A fault in shared code ends the shared call. A fault in the root,
which has no caller, stops the machine.

## Loading

Loading a closure measures every image and resolves every slot to the
loaded image with that identity. A closure with a slot that resolves to
nothing is refused before any of it runs.

Because an image's identity covers its header, and its header holds the
identities of its references, the identity of a root covers every byte of
its closure. That one value is what a machine would report to a remote
verifier.

## The prototype

The prototype in this repository is a machine-mode monitor for a stock
RV64IM hart. It differs from the text above in these ways:

- The instructions trap as illegal and the monitor emulates them. A call and
  its return cost about 1,900 machine-mode instructions. See
  [design.md](design.md#what-it-costs).
- The memory rule is enforced with PMP, reprogrammed on every call and
  return. PMP ranges are multiples of four bytes, so the end of a lend is
  rounded up by as much as three bytes.
- QEMU's `virt` machine has 16 PMP entries, which leaves room for four
  lends per call.
- There is no stack mark. The monitor gives an image its stack 512 bytes at
  a time and takes an access fault just below that as the stack growing.
  The monitor then knows how deep the stack went to the nearest 512 bytes,
  and zeroes that much.

- The trusted stack is 16 frames deep, the store table holds 16 images, and
  an image has at most 8 references.
- There is one hart, no paging and no supervisor mode. The monitor is also
  the kernel, with two system calls.
- An image is measured whole when it is loaded. A system with demand paging
  would need a hash tree over the image, as fs-verity has, to check a page
  when the page is first mapped.
