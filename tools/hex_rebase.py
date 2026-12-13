#!/usr/bin/env python3
"""Shift every address in an Intel HEX file by a multiple of 64 KiB.

usage: hex_rebase.py <in.hex> <out.hex> <offset>      (offset may be negative)

Used for TrustZone: the secure image is linked at its secure alias
(0x0C000000) but programmers write flash through the physical/non-secure
alias (0x08000000). Only type-04 "extended linear address" records change,
so the data records and their checksums stay byte-identical.
"""
import sys


def main():
    src, dst, offset = sys.argv[1], sys.argv[2], int(sys.argv[3], 0)
    if offset % 0x10000:
        sys.exit("hex_rebase: offset must be a multiple of 0x10000")
    out = []
    for line in open(src, encoding="ascii"):
        line = line.strip()
        if line[7:9] == "04":  # :02 0000 04 HHHH CC
            upper = (int(line[9:13], 16) + offset // 0x10000) & 0xFFFF
            rec = bytes([2, 0, 0, 4, upper >> 8, upper & 0xFF])
            line = ":" + rec.hex().upper() + f"{(-sum(rec)) & 0xFF:02X}"
        out.append(line)
    with open(dst, "w", encoding="ascii") as f:
        f.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
