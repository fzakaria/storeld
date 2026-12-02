#!/usr/bin/env python3
"""Write the data file the site's playground reads.

    site-data.py <manifest.json> <out.json>

The manifest lists scenarios, and for each one its store paths with
the image, the linked ELF and the C sources. For every store path the
output holds what `xnix-ld audit --json` says about the image, the
text of the sources, and the disassembly with the source line each
instruction came from.

The programs to run come from the environment: XNIX_LD and OBJDUMP.
"""

import json
import os
import re
import subprocess
import sys
from pathlib import Path

XNIX_LD = os.environ.get("XNIX_LD", "xnix-ld")
OBJDUMP = os.environ.get("OBJDUMP", "objdump")

# The lines of `objdump --disassemble --line-numbers` that matter.
SYMBOL_LINE = re.compile(r"^[0-9a-f]+ <(?P<symbol>[^>]+)>:$")
SOURCE_LINE = re.compile(r"^(?P<file>/\S+):(?P<line>\d+)(?: \(discriminator \d+\))?$")
INSN_LINE = re.compile(r"^\s*(?P<addr>[0-9a-f]+):\s+(?P<bytes>[0-9a-f]{8})\s+(?P<text>.+)$")

# The section the image's header is linked into; its bytes are tables, not code.
HEADER_SECTION = ".xnix.header"


def audit(image: str, others: list[str]) -> dict:
    """What xnix-ld says about image.

    Whether an import is shared code is written in the image the import
    comes from, so xnix-ld is given the scenario's other images to look in.
    """
    refs = [flag for other in others for flag in ("--ref", other)]
    output = subprocess.run(
        [XNIX_LD, "audit", "--json", *refs, image], check=True, capture_output=True, text=True
    ).stdout
    return json.loads(output)[0]


def disassemble(elf: str) -> list[dict]:
    """The instructions of an ELF, each with its symbol and source line."""
    output = subprocess.run(
        [OBJDUMP, "--disassemble", "--line-numbers", "--section=.text", elf],
        check=True,
        capture_output=True,
        text=True,
    ).stdout

    instructions = []
    symbol = None
    source = None
    for line in output.splitlines():
        if match := SYMBOL_LINE.match(line):
            # A new function: the previous function's source line no longer applies.
            symbol = match["symbol"]
            source = None
            continue
        if match := SOURCE_LINE.match(line):
            source = (Path(match["file"]).name, int(match["line"]))
            continue
        if match := INSN_LINE.match(line):
            # objdump separates the mnemonic from the operands with a tab.
            mnemonic, _, operands = match["text"].partition("\t")
            instruction = {
                "addr": int(match["addr"], 16),
                "bytes": match["bytes"],
                "mnemonic": mnemonic.strip(),
                "operands": operands.strip(),
                "symbol": symbol,
            }
            if source is not None:
                instruction["file"], instruction["line"] = source
            instructions.append(instruction)
    return instructions


def store_path(entry: dict, images: list[str]) -> dict:
    data = audit(entry["image"], images)
    data["sources"] = [
        {"name": Path(path).name.split("-", 1)[-1], "text": Path(path).read_text()}
        for path in entry["sources"]
    ]
    # The kernel's image is a header with no code behind it.
    data["asm"] = disassemble(entry["elf"]) if data["kind"] == "store-path" else []
    return data


def main() -> None:
    manifest_path, out_path = sys.argv[1:3]
    manifest = json.loads(Path(manifest_path).read_text())

    for scenario in manifest["scenarios"]:
        entries = scenario.pop("storePathInputs")
        images = [entry["image"] for entry in entries]
        scenario["storePaths"] = [store_path(entry, images) for entry in entries]

    Path(out_path).write_text(json.dumps(manifest))


if __name__ == "__main__":
    main()
