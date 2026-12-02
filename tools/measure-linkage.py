#!/usr/bin/env python3
"""Measure how real programs on a NixOS machine are linked.

    measure-linkage.py <out dir> <name>=<program>...

For each program, with everything `ldd` lists for it, two files are
written to the output directory:

    relocations.csv   how many relocations the dynamic linker binds by
                      looking a symbol up by name, and how many store
                      paths the process is made of
    reach.csv         for each of those store paths, how many of the
                      others it references, and how many it can reach
                      through references

The numbers in docs/design.md come from this script. It needs `ldd`,
`readelf` and `nix-store` on PATH.
"""

import csv
import os
import re
import subprocess
import sys
from pathlib import Path

STORE_PATH = re.compile(r"(/nix/store/[^/]+)")
LDD_LINE = re.compile(r"(?:=> |^\s*)(/\S+) \(0x")

# x86-64 relocation types that name a symbol the dynamic linker has to
# find, as `readelf --wide` spells them.
NAMED_TYPES = {
    "R_X86_64_JUMP_SLOT",
    "R_X86_64_GLOB_DAT",
    "R_X86_64_64",
    "R_X86_64_COPY",
    "R_X86_64_TPOFF64",
    "R_X86_64_DTPMOD64",
    "R_X86_64_DTPOFF64",
}

# Columns of `readelf --relocs --wide`: offset, info, type, value, name.
TYPE_COLUMN = 2
COLUMNS_WITH_SYMBOL = 5


def run(*command: str) -> str:
    return subprocess.run(command, capture_output=True, text=True, check=False).stdout


def objects_of(program: str) -> list[str]:
    """The program and every shared object the dynamic linker loads for it."""
    loaded = [os.path.realpath(program)]
    for line in run("ldd", program).splitlines():
        if match := LDD_LINE.search(line):
            loaded.append(os.path.realpath(match[1]))
    return loaded


def named_relocations(path: str) -> int:
    """Relocations in one object that are bound by symbol name."""
    count = 0
    for line in run("readelf", "--relocs", "--wide", path).splitlines():
        fields = line.split()
        if len(fields) < COLUMNS_WITH_SYMBOL:
            continue
        if fields[TYPE_COLUMN] in NAMED_TYPES:
            count += 1
    return count


def store_paths_of(objects: list[str]) -> list[str]:
    found = {match[1] for path in objects if (match := STORE_PATH.match(path))}
    return sorted(found)


def references_within(paths: list[str]) -> dict[str, set[str]]:
    """For each store path, its references that are also in paths."""
    inside = set(paths)
    references = {}
    for path in paths:
        listed = run("nix-store", "--query", "--references", path).split()
        references[path] = {ref for ref in listed if ref in inside and ref != path}
    return references


def reachable(path: str, references: dict[str, set[str]]) -> set[str]:
    """Every store path that path can get to by following references."""
    seen: set[str] = set()
    todo = [path]
    while todo:
        for ref in references[todo.pop()]:
            if ref not in seen:
                seen.add(ref)
                todo.append(ref)
    return seen


def main() -> None:
    out = Path(sys.argv[1])
    programs = [argument.split("=", 1) for argument in sys.argv[2:]]

    with (
        (out / "relocations.csv").open("w", newline="") as relocations_file,
        (out / "reach.csv").open("w", newline="") as reach_file,
    ):
        relocations = csv.writer(relocations_file)
        relocations.writerow(["program", "objects", "store_paths", "named_relocations"])
        reach = csv.writer(reach_file)
        reach.writerow(["program", "store_path", "others", "references", "reachable"])

        for name, program in programs:
            objects = objects_of(program)
            paths = store_paths_of(objects)
            named = sum(named_relocations(path) for path in objects)
            relocations.writerow([name, len(objects), len(paths), named])

            references = references_within(paths)
            for path in paths:
                # Drop "/nix/store/<hash>-" so the file reads as package names.
                label = path.split("-", 1)[1]
                reach.writerow(
                    [
                        name,
                        label,
                        len(paths) - 1,
                        len(references[path]),
                        len(reachable(path, references)),
                    ]
                )


if __name__ == "__main__":
    main()
