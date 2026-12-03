#!/usr/bin/env python3
"""Run an O(N * M) scaling sweep comparing ELF + ld.so against storeld."""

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


def measure_startup_ms(cmd: list[str], runs: int) -> float:
    # Warm page cache first.
    for _ in range(3):
        subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    samples = []
    for _ in range(runs):
        t0 = time.perf_counter_ns()
        subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        samples.append((time.perf_counter_ns() - t0) / 1_000_000.0)
    return round(statistics.median(samples), 3)


def measure_smaps(cmd: list[str]) -> tuple[int, int]:
    out = subprocess.run(cmd, check=True, capture_output=True, text=True).stdout
    return parse_smaps_kb(out, "Rss"), parse_smaps_kb(out, "Anonymous")


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--spawns", type=int, default=15)
    parser.add_argument("--json", type=Path)
    args = parser.parse_args()

    cases = json.loads(args.manifest.read_text())
    rows = []

    print(
        f"{'Symbols':>9} {'Libs':>5} | {'ELF NOW ms':>11} {'ELF lazy ms':>12} {'storeld ms':>11} "
        f"{'Speedup':>8} | {'ELF Anon':>9} {'storeld Anon':>12} | {'ELF MB':>7} {'storeld MB':>10}"
    )
    print("-" * 114)

    for case in cases:
        syms = case["symbols"]
        libs = case["libs"]
        elf_now = [case["elfNow"]]
        elf_lazy = [case["elfLazy"]]
        storeld_cmd = [case["storeldRun"], case["storeldRoot"]]

        # Correctness check: both ELF and storeld compute the exact same checksum across all symbols.
        acc_elf = subprocess.run(elf_now, check=True, capture_output=True, text=True).stdout.strip()
        acc_sld = subprocess.run(
            storeld_cmd, check=True, capture_output=True, text=True
        ).stdout.strip()
        assert acc_elf == acc_sld, f"checksum mismatch at {syms}: {acc_elf} vs {acc_sld}"

        # Use fewer spawns on huge ELF cases that take hundreds of ms each.
        elf_runs = args.spawns if syms <= 50000 else max(5, args.spawns // 3)
        t_now = measure_startup_ms([*elf_now, "noop"], elf_runs)
        t_lazy = measure_startup_ms([*elf_lazy, "noop"], args.spawns)
        t_sld = measure_startup_ms([*storeld_cmd, "noop"], args.spawns)

        rss_elf, anon_elf = measure_smaps([*elf_now, "smaps"])
        rss_sld, anon_sld = measure_smaps([*storeld_cmd, "smaps"])

        elf_mb = round(sum(Path(p).stat().st_size for p in case["elfFiles"]) / (1024 * 1024), 2)
        sld_mb = round(sum(Path(p).stat().st_size for p in case["storeldFiles"]) / (1024 * 1024), 2)
        speedup = round(t_now / t_sld, 1) if t_sld > 0 else 0.0

        rows.append(
            {
                "symbols": syms,
                "libs": libs,
                "elfNowMs": t_now,
                "elfLazyMs": t_lazy,
                "storeldMs": t_sld,
                "speedupVsNow": speedup,
                "elfRssKb": rss_elf,
                "elfAnonKb": anon_elf,
                "storeldRssKb": rss_sld,
                "storeldAnonKb": anon_sld,
                "elfMb": elf_mb,
                "storeldMb": sld_mb,
            }
        )
        print(
            f"{syms:>9,} {libs:>5} | {t_now:>8.2f} ms {t_lazy:>9.2f} ms {t_sld:>8.2f} ms "
            f"{speedup:>7.1f}x | {anon_elf:>6,} KB {anon_sld:>9,} KB | {elf_mb:>6.1f}M {sld_mb:>9.1f}M"
        )

    if args.json:
        args.json.write_text(json.dumps(rows, indent=2) + "\n")


if __name__ == "__main__":
    main()
