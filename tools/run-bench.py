#!/usr/bin/env python3
"""Run apples-to-apples Linux benchmarks: ELF + ld.so vs. storeld store-path linking.

Measures on real Linux:
  1. Load-time fixups (ELF named relocations vs. storeld slot-base writes)
  2. Total closure bytes on disk (including ELF dynamic metadata vs. .sld images)
  3. Process startup latency (median & p95 over N spawns of `noop`)
  4. Private_Dirty and Pss_Dirty RAM from /proc/self/smaps_rollup
  5. Cross-library call dispatch across all N * M symbols (ns/call)
"""

import argparse
import json
import re
import statistics
import subprocess
import time
from pathlib import Path


def parse_smaps_kb(output: str, field: str) -> int:
    match = re.search(rf"^{field}:\s+(\d+)\s+kB$", output, re.MULTILINE)
    return int(match.group(1)) if match else -1


def count_elf_relocs(readelf: str, paths: list[Path]) -> int:
    named_types = {
        "R_X86_64_JUMP_SLOT",
        "R_X86_64_GLOB_DAT",
        "R_X86_64_64",
        "R_X86_64_COPY",
        "R_AARCH64_JUMP_SLOT",
        "R_AARCH64_GLOB_DAT",
        "R_AARCH64_ABS64",
        "R_AARCH64_COPY",
    }
    total = 0
    for path in paths:
        out = subprocess.run(
            [readelf, "--relocs", "--wide", str(path)],
            check=True,
            capture_output=True,
            text=True,
        ).stdout
        for line in out.splitlines():
            fields = line.split()
            if len(fields) >= 5 and fields[2] in named_types:
                total += 1
    return total


def measure_startup_us(cmd: list[str], runs: int) -> tuple[float, float]:
    # Warm the page cache first.
    for _ in range(10):
        subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    samples = []
    for _ in range(runs):
        t0 = time.perf_counter_ns()
        subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        dt = (time.perf_counter_ns() - t0) / 1000.0
        samples.append(dt)
    samples.sort()
    median = statistics.median(samples)
    p95 = samples[int(len(samples) * 0.95)]
    return round(median, 1), round(p95, 1)


def measure_smaps(cmd: list[str]) -> tuple[int, int, int]:
    out = subprocess.run(cmd, check=True, capture_output=True, text=True).stdout
    return (
        parse_smaps_kb(out, "Rss"),
        parse_smaps_kb(out, "Anonymous"),
        parse_smaps_kb(out, "Private_Dirty"),
    )


def measure_dispatch_ns(cmd: list[str], total_syms: int, rounds: int) -> tuple[float, str]:
    out = subprocess.run(
        [*cmd, "dispatch", str(rounds)], check=True, capture_output=True, text=True
    ).stdout.strip()
    m_acc = re.search(r"acc=(\d+)", out)
    m_ns = re.search(r"ns=(\d+)", out)
    assert m_acc and m_ns, f"unexpected dispatch output: {out!r}"
    ns_per_call = int(m_ns.group(1)) / (total_syms * rounds)
    return round(ns_per_call, 3), m_acc.group(1)


def total_bytes(paths: list[Path]) -> int:
    return sum(p.stat().st_size for p in paths)


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--elf-now", type=Path, required=True)
    parser.add_argument("--elf-lazy", type=Path, required=True)
    parser.add_argument("--elf-lib", type=Path, action="append", default=[])
    parser.add_argument("--storeld-run", type=Path, required=True)
    parser.add_argument("--storeld-root", type=Path, required=True)
    parser.add_argument("--storeld-image", type=Path, action="append", default=[])
    parser.add_argument("--readelf", default="llvm-readelf")
    parser.add_argument("--syms", type=int, default=5000)
    parser.add_argument("--spawns", type=int, default=200)
    parser.add_argument("--rounds", type=int, default=400)
    parser.add_argument("--json", type=Path)
    args = parser.parse_args()

    elf_files_now = [args.elf_now, *args.elf_lib]
    elf_files_lazy = [args.elf_lazy, *args.elf_lib]
    storeld_files = [args.storeld_root, *args.storeld_image]

    elf_relocs = count_elf_relocs(args.readelf, elf_files_now)
    # In storeld-run, each image writes nrefs slot pointers; root references N libs + libc.
    stats_out = subprocess.run(
        [str(args.storeld_run), "--stats", str(args.storeld_root), "noop"],
        check=True,
        capture_output=True,
        text=True,
    ).stderr
    m_slots = re.search(r"(\d+) slot writes", stats_out)
    m_imports = re.search(r"(\d+) imports", stats_out)
    storeld_slot_writes = int(m_slots.group(1)) if m_slots else len(args.storeld_image)
    storeld_imports = int(m_imports.group(1)) if m_imports else args.syms

    configs = [
        (
            "ELF + ld.so (BIND_NOW / Full RELRO)",
            [str(args.elf_now)],
            elf_relocs,
            total_bytes(elf_files_now),
        ),
        ("ELF + ld.so (lazy PLT)", [str(args.elf_lazy)], elf_relocs, total_bytes(elf_files_lazy)),
        (
            "storeld (storeld-run)",
            [str(args.storeld_run), str(args.storeld_root)],
            storeld_slot_writes,
            total_bytes(storeld_files),
        ),
        (
            "storeld (storeld-run --verify SHA-256)",
            [str(args.storeld_run), "--verify", str(args.storeld_root)],
            storeld_slot_writes,
            total_bytes(storeld_files),
        ),
    ]

    results = []
    accs = set()
    for label, base_cmd, fixups, disk_bytes in configs:
        med_us, p95_us = measure_startup_us([*base_cmd, "noop"], args.spawns)
        rss_kb, anon_kb, priv_dirty = measure_smaps([*base_cmd, "smaps"])
        ns_call, acc = measure_dispatch_ns(base_cmd, args.syms, args.rounds)
        accs.add(acc)
        results.append(
            {
                "label": label,
                "fixups": fixups,
                "diskBytes": disk_bytes,
                "startupMedianUs": med_us,
                "startupP95Us": p95_us,
                "rssKb": rss_kb,
                "anonKb": anon_kb,
                "privateDirtyKb": priv_dirty,
                "dispatchNsPerCall": ns_call,
            }
        )

    assert len(accs) == 1, f"checksum mismatch across ELF and storeld runs: {accs}"

    payload = {
        "symbols": args.syms,
        "imports": storeld_imports,
        "storePaths": len(storeld_files),
        "spawns": args.spawns,
        "rounds": args.rounds,
        "loaderBytes": args.storeld_run.stat().st_size,
        "results": results,
    }

    if args.json:
        args.json.write_text(json.dumps(payload, indent=2) + "\n")

    print(
        f"Benchmark: {args.syms} cross-library symbols across {len(storeld_files)} store paths "
        f"({args.spawns} spawns, {args.rounds} dispatch rounds)\n"
    )
    print(
        f"{'Runtime':<36} {'Fixups':>8} {'Disk KB':>9} {'Start med':>11} {'RSS KB':>8} {'Anon KB':>9} {'Call ns':>9}"
    )
    print("-" * 98)
    for row in results:
        print(
            f"{row['label']:<36} "
            f"{row['fixups']:>8,} "
            f"{row['diskBytes'] / 1024:>8.1f} "
            f"{row['startupMedianUs']:>8.1f} us "
            f"{row['rssKb']:>7} "
            f"{row['anonKb']:>8} "
            f"{row['dispatchNsPerCall']:>8.3f}"
        )


if __name__ == "__main__":
    main()
