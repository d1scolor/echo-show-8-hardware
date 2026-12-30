#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Writes the three files the ISP module (dip_lab) reads: a tone curve and two lens-shading tables.

    make-isp-files.py OUT                     the sRGB curve, no lens correction
    make-isp-files.py OUT --gamma 2.2         a plain power curve
    make-isp-files.py OUT --curve FILE        your own curve: 193 whole numbers, 0 to 1023, never
                                              falling, separated by spaces, commas or new lines

The curve is the output at 193 points of the 12-bit linear input: 0 to 504 in steps of 8, 512 to
1008 in steps of 16, then 1024 to 4096 in steps of 32. The shading tables written here are neutral
(a gain of 1 everywhere). For real ones, measure your own unit: docs/camera-isp.md has the layout.
"""
import argparse
import re
import struct
from pathlib import Path

POINTS = [*range(0, 512, 8), *range(512, 1024, 16), *range(1024, 4097, 32)]
CELLS, WORDS = 16 * 16 * 4, 12      # a 16x16 grid, four Bayer colours, 12 words each
AXES = (1056 + 784) * 8


def srgb(x):
    return 12.92 * x if x <= 0.0031308 else 1.055 * x ** (1 / 2.4) - 0.055


def check(curve):
    if len(curve) != len(POINTS):
        raise SystemExit(f"a curve has {len(POINTS)} points, not {len(curve)}")
    if min(curve) < 0 or max(curve) > 1023 or curve != sorted(curve):
        raise SystemExit("curve points must be 0 to 1023 and never fall")
    return curve


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out", type=Path)
    kind = ap.add_mutually_exclusive_group()
    kind.add_argument("--gamma", type=float)
    kind.add_argument("--curve", type=Path)
    a = ap.parse_args()
    if a.curve:
        text = a.curve.read_text()
        if re.search(r"[^\d\s,]", text):
            raise SystemExit("the curve file may hold only whole numbers")
        curve = [int(n) for n in re.findall(r"\d+", text)]
    else:
        if a.gamma is not None and a.gamma <= 0:
            raise SystemExit("gamma must be above 0")
        shape = (lambda x: x ** (1 / a.gamma)) if a.gamma else srgb
        curve = [round(1023 * shape(p / 4096)) for p in POINTS]
    check(curve)
    # Eleven polynomial terms of 0, then the constant: 4096 is a gain of 1.
    bank = struct.pack(f"<{WORDS}H", *[0] * (WORDS - 1), 4096) * CELLS
    a.out.mkdir(parents=True, exist_ok=True)
    (a.out / "tone-curve.bin").write_bytes(b"ATHTONE1" + struct.pack(f"<{len(curve)}H", *curve))
    (a.out / "lens-shading.bin").write_bytes(b"ATHLSC01" + bank + bytes(AXES))
    (a.out / "lens-shading-ratios.bin").write_bytes(b"ATHLSR01" + bank * 6)
    print(f"wrote tone-curve.bin, lens-shading.bin and lens-shading-ratios.bin to {a.out}")


main()
