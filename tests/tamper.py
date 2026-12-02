#!/usr/bin/env python3
"""Flip one byte of one image inside a closure.

    tamper.py <closure> <image> <out>

The image is found in the closure by its bytes. The byte changed is
the first instruction after the xentry of the image's first export,
where a patch to the export's behaviour would start.
"""

import struct
import sys
from pathlib import Path

# struct xnix_header up to exports_off, and the first struct xnix_export.
HEADER_TO_EXPORTS = struct.Struct("<8s11I")
EXPORT_OFFSET = struct.Struct("<I")
INSN_SIZE = 4
FLIP = 0xFF


def main() -> None:
    closure_path, image_path, out_path = map(Path, sys.argv[1:4])
    closure = bytearray(closure_path.read_bytes())
    image = image_path.read_bytes()

    start = closure.find(image)
    if start < 0:
        sys.exit(f"tamper: {image_path} is not in {closure_path}")

    exports_off = HEADER_TO_EXPORTS.unpack_from(image)[-1]
    (first_export,) = EXPORT_OFFSET.unpack_from(image, exports_off)

    closure[start + first_export + INSN_SIZE] ^= FLIP
    out_path.write_bytes(closure)


if __name__ == "__main__":
    main()
