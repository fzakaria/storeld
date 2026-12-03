#!/usr/bin/env python3
"""Generate a fast-assembling O(N * M) scaling benchmark for ELF vs. storeld.

Produces L shared libraries exporting S functions each (L * S symbols total)
with realistic C++-length mangled symbol names, plus a root program that calls
all L * S symbols. Emits x86_64 assembly (.S) for the generated functions so
even 200,000+ symbols assemble in seconds while producing genuine ELF and
storeld binaries.
"""

import argparse
from pathlib import Path


def sym_name(lib: int, sym: int) -> str:
    return f"_ZN5folly6detail14storeld_bench214module_group{lib:02d}21process_item_{sym:05d}Em"


def generate(out: Path, nlibs: int, syms_per_lib: int) -> None:
    out.mkdir(parents=True, exist_ok=True)

    for lib in range(nlibs):
        lines = [".text"]
        for sym in range(syms_per_lib):
            name = sym_name(lib, sym)
            delta = ((lib * 31 + sym) & 0x7F) + 1
            lines += [
                f".globl {name}",
                f".type {name}, @function",
                f"{name}:",
                f"    leaq {delta}(%rdi), %rax",
                "    ret",
            ]
        (out / f"mod{lib:02d}.S").write_text("\n".join(lines) + "\n")

    # Root caller invokes every exported function across all L libraries.
    call_lines = [
        ".text",
        ".globl run_all",
        ".type run_all, @function",
        "run_all:",
        "    pushq %rbp",
        "    movq %rsp, %rbp",
        "    movq %rdi, %rax",
    ]
    for lib in range(nlibs):
        for sym in range(syms_per_lib):
            name = sym_name(lib, sym)
            call_lines += [
                "    movq %rax, %rdi",
                f"    call {name}",
            ]
    call_lines += [
        "    popq %rbp",
        "    ret",
    ]
    (out / "scale_calls.S").write_text("\n".join(call_lines) + "\n")

    main_c = """\
#include <libc.h>

unsigned long run_all(unsigned long acc);

static int streq(const char *a, const char *b) {
  while (*a != '\\0' && *a == *b) {
    a++;
    b++;
  }
  return *a == *b;
}

static void put_u64(unsigned long v) {
  char buf[24];
  unsigned long i = 0;
  if (v == 0) {
    buf[i++] = '0';
  } else {
    while (v > 0) {
      buf[i++] = (char)('0' + (v % 10));
      v /= 10;
    }
    for (unsigned long j = 0; j < i / 2; j++) {
      char t = buf[j];
      buf[j] = buf[i - 1 - j];
      buf[i - 1 - j] = t;
    }
  }
  write_out(buf, i);
}

int main(int argc, char **argv) {
  if (argc >= 2 && streq(argv[1], "noop")) {
    return 0;
  }
  if (argc >= 2 && streq(argv[1], "smaps")) {
    print_file("/proc/self/smaps_rollup");
    return 0;
  }
  unsigned long acc = run_all(0);
  puts("acc=");
  put_u64(acc);
  puts("\\n");
  return 0;
}
"""
    (out / "scale_main.c").write_text(main_c)


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--libs", type=int, default=40)
    parser.add_argument("--syms-per-lib", type=int, default=5000)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    generate(args.out, args.libs, args.syms_per_lib)


if __name__ == "__main__":
    main()
