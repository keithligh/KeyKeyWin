#!/usr/bin/env python3
"""
GenerateIcon.py
Deterministic pure-stdlib Win32 multi-resolution .ico generator for KeyKeyWin.
Produces standard uncompressed 32-bit BGRA DIB entries (16x16, 32x32, 48x48)
compatible with rc.exe, Roslyn csc.exe, and Windows 11 TSF profile registration.
"""

import argparse
import math
import os
import struct
from typing import List, Tuple


def clamp01(val: float) -> float:
    return 0.0 if val < 0.0 else (1.0 if val > 1.0 else val)


def sd_rounded_box(px: float, py: float, bx: float, by: float, radius: float) -> float:
    qx = abs(px) - bx + radius
    qy = abs(py) - by + radius
    outside = math.hypot(max(qx, 0.0), max(qy, 0.0))
    inside = min(max(qx, qy), 0.0)
    return outside + inside - radius


def dist_to_segment(px: float, py: float, ax: float, ay: float, bx: float, by: float) -> float:
    vx = bx - ax
    vy = by - ay
    wx = px - ax
    wy = py - ay
    seg_len_sq = vx * vx + vy * vy
    if seg_len_sq <= 1e-12:
        return math.hypot(wx, wy)
    t = clamp01((wx * vx + wy * vy) / seg_len_sq)
    dx = px - (ax + t * vx)
    dy = py - (ay + t * vy)
    return math.hypot(dx, dy)


def sample_icon_pixel(u: float, v: float) -> Tuple[float, float, float, float]:
    """Sample straight RGBA in [0, 1] at normalized icon coordinates (u, v) in [0, 1]."""
    cx = u - 0.5
    cy = v - 0.5
    half_box = 0.44
    corner_radius = 0.16
    box_sd = sd_rounded_box(cx, cy, half_box, half_box, corner_radius)

    if box_sd > 0.0:
        return (0.0, 0.0, 0.0, 0.0)

    # Windows 11 Fluent blue vertical gradient (#1B84E1 -> #0B5698)
    grad_t = clamp01((v - 0.06) / 0.88)
    r = (0x1B / 255.0) * (1.0 - grad_t) + (0x0B / 255.0) * grad_t
    g = (0x84 / 255.0) * (1.0 - grad_t) + (0x56 / 255.0) * grad_t
    b = (0xE1 / 255.0) * (1.0 - grad_t) + (0x98 / 255.0) * grad_t

    # Subtle bright rim inside the keycap border
    if box_sd > -0.045:
        rim_mix = 0.28 * (1.0 - grad_t * 0.55)
        r = r * (1.0 - rim_mix) + (0x5E / 255.0) * rim_mix
        g = g * (1.0 - rim_mix) + (0xC2 / 255.0) * rim_mix
        b = b * (1.0 - rim_mix) + 1.0 * rim_mix

    # Crisp geometric white "K" monogram
    stroke_r = 0.062
    d_stem = dist_to_segment(u, v, 0.34, 0.25, 0.34, 0.75)
    d_upper = dist_to_segment(u, v, 0.37, 0.50, 0.67, 0.25)
    d_lower = dist_to_segment(u, v, 0.43, 0.47, 0.68, 0.75)
    glyph_dist = min(d_stem, d_upper, d_lower)

    if glyph_dist <= stroke_r:
        return (1.0, 1.0, 1.0, 1.0)

    return (r, g, b, 1.0)


def render_frame_dib(size: int) -> bytes:
    """Render an uncompressed 32-bit BGRA BITMAPINFOHEADER + XOR + AND mask entry."""
    sub = 4
    inv_sub_sq = 1.0 / (sub * sub)

    # Bottom-up BGRA pixel rows
    xor_rows = bytearray()
    mask_stride = ((size + 31) // 32) * 4
    and_rows = bytearray()

    for y in range(size - 1, -1, -1):
        mask_row = bytearray(mask_stride)
        for x in range(size):
            sum_r = 0.0
            sum_g = 0.0
            sum_b = 0.0
            sum_a = 0.0
            for sy in range(sub):
                v = (y + (sy + 0.5) / sub) / size
                for sx in range(sub):
                    u = (x + (sx + 0.5) / sub) / size
                    pr, pg, pb, pa = sample_icon_pixel(u, v)
                    sum_r += pr * pa
                    sum_g += pg * pa
                    sum_b += pb * pa
                    sum_a += pa

            alpha = sum_a * inv_sub_sq
            if alpha > 1e-6:
                r = clamp01((sum_r * inv_sub_sq) / alpha)
                g = clamp01((sum_g * inv_sub_sq) / alpha)
                b = clamp01((sum_b * inv_sub_sq) / alpha)
            else:
                r = g = b = 0.0

            b_byte = int(round(b * 255.0))
            g_byte = int(round(g * 255.0))
            r_byte = int(round(r * 255.0))
            a_byte = int(round(clamp01(alpha) * 255.0))
            xor_rows.extend((b_byte, g_byte, r_byte, a_byte))

            if a_byte < 128:
                mask_row[x >> 3] |= (0x80 >> (x & 7))
        and_rows.extend(mask_row)

    image_size = len(xor_rows) + len(and_rows)
    header = struct.pack(
        "<IIIHHIIIIII",
        40,          # biSize
        size,        # biWidth
        size * 2,    # biHeight (XOR + AND)
        1,           # biPlanes
        32,          # biBitCount
        0,           # biCompression (BI_RGB)
        image_size,  # biSizeImage
        0,           # biXPelsPerMeter
        0,           # biYPelsPerMeter
        0,           # biClrUsed
        0,           # biClrImportant
    )
    return header + bytes(xor_rows) + bytes(and_rows)


def write_ico(output_path: str, sizes: List[int]) -> None:
    frames = [(sz, render_frame_dib(sz)) for sz in sizes]
    parent = os.path.dirname(os.path.abspath(output_path))
    if parent:
        os.makedirs(parent, exist_ok=True)

    icon_dir = struct.pack("<HHH", 0, 1, len(frames))
    offset = 6 + 16 * len(frames)
    entries = bytearray()
    payload = bytearray()

    for sz, dib in frames:
        dim = 0 if sz >= 256 else sz
        entries.extend(
            struct.pack(
                "<BBBBHHII",
                dim,        # bWidth
                dim,        # bHeight
                0,          # bColorCount
                0,          # bReserved
                1,          # wPlanes
                32,         # wBitCount
                len(dib),   # dwBytesInRes
                offset,     # dwImageOffset
            )
        )
        payload.extend(dib)
        offset += len(dib)

    with open(output_path, "wb") as f:
        f.write(icon_dir)
        f.write(entries)
        f.write(payload)


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate KeyKey.ico for KeyKeyWin")
    parser.add_argument("--output", required=True, help="Output .ico file path")
    args = parser.parse_args()
    write_ico(args.output, [16, 32, 48])
    print(f"[GenerateIcon] Wrote {args.output} ({os.path.getsize(args.output):,} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
