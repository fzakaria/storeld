#!/usr/bin/env python3
"""Generate a realistic multi-library C workload for ELF vs. storeld benchmarks.

Creates N libraries, each exporting M functions (N * M cross-store-path
symbols total), plus a root program that calls all N * M functions. The exact
same C sources compile to both standard ELF shared libraries (linked via
ld.so) and storeld store-path images (linked via storeld).
"""

import argparse
from pathlib import Path


def generate(out: Path, nlibs: int, syms_per_lib: int) -> None:
    out.mkdir(parents=True, exist_ok=True)

    for lib in range(nlibs):
        hdr_lines = [f"#ifndef BENCH_MOD{lib}_H", f"#define BENCH_MOD{lib}_H"]
        src_lines = [f'#include "mod{lib}.h"']
        for sym in range(syms_per_lib):
            fn = f"mod{lib}_fn_{sym}"
            salt = (lib * 65537 + sym * 2654435761) & 0xFFFFFFFF
            hdr_lines.append(f"unsigned long {fn}(unsigned long x);")
            src_lines.append(
                f"unsigned long {fn}(unsigned long x) {{ return (x ^ 0x{salt:08x}ul) + {sym + 1}ul; }}"
            )
        hdr_lines.append("#endif")
        (out / f"mod{lib}.h").write_text("\n".join(hdr_lines) + "\n")
        (out / f"mod{lib}.c").write_text("\n".join(src_lines) + "\n")

    main_lines = ["#include <libc.h>"]
    for lib in range(nlibs):
        main_lines.append(f'#include "mod{lib}.h"')

    main_lines += [
        "",
        "static int streq(const char *a, const char *b) {",
        "  while (*a != '\\0' && *a == *b) { a++; b++; }",
        "  return *a == *b;",
        "}",
        "",
        "static unsigned long parse_u64(const char *s) {",
        "  unsigned long v = 0;",
        "  while (*s >= '0' && *s <= '9') { v = v * 10 + (unsigned long)(*s - '0'); s++; }",
        "  return v;",
        "}",
        "",
        "static void put_u64(unsigned long v) {",
        "  char buf[24];",
        "  unsigned long i = 0;",
        "  if (v == 0) { buf[i++] = '0'; }",
        "  else {",
        "    while (v > 0) { buf[i++] = (char)('0' + (v % 10)); v /= 10; }",
        "    for (unsigned long j = 0; j < i / 2; j++) {",
        "      char t = buf[j]; buf[j] = buf[i - 1 - j]; buf[i - 1 - j] = t;",
        "    }",
        "  }",
        "  write_out(buf, i);",
        "}",
        "",
        "__attribute__((noinline)) static unsigned long run_round(unsigned long acc) {",
    ]

    for lib in range(nlibs):
        for sym in range(syms_per_lib):
            main_lines.append(f"  acc = mod{lib}_fn_{sym}(acc);")

    main_lines += [
        "  return acc;",
        "}",
        "",
        "int main(int argc, char **argv) {",
        '  if (argc >= 2 && streq(argv[1], "noop")) {',
        "    return 0;",
        "  }",
        '  if (argc >= 2 && streq(argv[1], "smaps")) {',
        '    print_file("/proc/self/smaps_rollup");',
        "    return 0;",
        "  }",
        '  if (argc >= 2 && streq(argv[1], "dispatch")) {',
        "    unsigned long rounds = (argc >= 3) ? parse_u64(argv[2]) : 200;",
        "    unsigned long t0 = now_ns();",
        "    unsigned long acc = 0x12345678ul;",
        "    for (unsigned long r = 0; r < rounds; r++) {",
        "      acc = run_round(acc);",
        "    }",
        "    unsigned long dt = now_ns() - t0;",
        '    puts("acc="); put_u64(acc); puts(" ns="); put_u64(dt); puts("\\n");',
        "    return 0;",
        "  }",
        "  unsigned long acc = run_round(0x12345678ul);",
        '  puts("bench ok: acc="); put_u64(acc); puts("\\n");',
        "  return 0;",
        "}",
    ]
    (out / "bench_main.c").write_text("\n".join(main_lines) + "\n")


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--libs", type=int, default=10)
    parser.add_argument("--syms-per-lib", type=int, default=500)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    generate(args.out, args.libs, args.syms_per_lib)


if __name__ == "__main__":
    main()
