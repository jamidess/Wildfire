# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
"""
LGPL v2.1 original procedural 256x256 2x2 snowflake texture atlas generator for Wildfire.

Generates indra/newview/skins/default/textures/weather_snowflakes_atlas.png entirely from
first-principles mathematics (zero external images or third-party assets):
  Tile (0, 0): 6-fold branched dendritic snow crystal with soft frost rim
  Tile (1, 0): 6-fold frosted hexagonal stellar plate crystal
  Tile (0, 1): Organic domain-warped aggregate snow clump A
  Tile (1, 1): Lighter irregular aggregate frost clump B

Rendered at 512x512 (4x supersampled) and Lanczos-downsampled to 256x256 RGBA PNG
(white RGB + density alpha, ~22 KB on disk, ~85 KB VRAM as R8_UNORM with full mip chain).
"""
from __future__ import annotations

import math
from pathlib import Path
import numpy as np
from PIL import Image, ImageFilter


def value_noise_2d(x: np.ndarray, y: np.ndarray, seed: int) -> np.ndarray:
    ix = np.floor(x).astype(np.int64)
    iy = np.floor(y).astype(np.int64)
    fx = x - ix
    fy = y - iy
    ux = fx * fx * (3.0 - 2.0 * fx)
    uy = fy * fy * (3.0 - 2.0 * fy)

    def h2(px: np.ndarray, py: np.ndarray) -> np.ndarray:
        n = (px * 374761393 + py * 668265263 + seed * 1442695041) & 0xFFFFFFFF
        n = ((n ^ (n >> 13)) * 1274126177) & 0xFFFFFFFF
        return ((n ^ (n >> 16)) & 0xFFFFFF).astype(np.float32) / float(0x1000000)

    n00 = h2(ix, iy)
    n10 = h2(ix + 1, iy)
    n01 = h2(ix, iy + 1)
    n11 = h2(ix + 1, iy + 1)
    return (n00 * (1.0 - ux) + n10 * ux) * (1.0 - uy) + (n01 * (1.0 - ux) + n11 * ux) * uy


def fbm2(x: np.ndarray, y: np.ndarray, seed: int, octaves: int = 5) -> np.ndarray:
    acc = np.zeros_like(x, dtype=np.float32)
    amp = 0.52
    freq = 1.0
    norm = 0.0
    for oi in range(octaves):
        acc += amp * value_noise_2d(x * freq, y * freq, seed + oi * 97)
        norm += amp
        freq *= 2.07
        amp *= 0.50
    return acc / max(norm, 1e-6)


def sd_capsule(px: np.ndarray, py: np.ndarray, ax: float, ay: float, bx: float, by: float) -> np.ndarray:
    pax = px - ax
    pay = py - ay
    bax = bx - ax
    bay = by - ay
    ba2 = max(bax * bax + bay * bay, 1e-8)
    h = np.clip((pax * bax + pay * bay) / ba2, 0.0, 1.0)
    dx = pax - bax * h
    dy = pay - bay * h
    return np.sqrt(dx * dx + dy * dy)


def sd_hex(px: np.ndarray, py: np.ndarray, r: float) -> np.ndarray:
    ax = np.abs(px)
    ay = np.abs(py)
    return np.maximum(ax * 0.8660254 + ay * 0.5, ay) - r


def fold_hex_sector(xx: np.ndarray, yy: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    ang = np.arctan2(yy, xx)
    sector = math.pi / 3.0
    a_mod = np.mod(ang + sector * 0.5, sector) - sector * 0.5
    a_abs = np.abs(a_mod)
    rad = np.sqrt(xx * xx + yy * yy)
    return rad * np.cos(a_abs), rad * np.sin(a_abs)


def stellar_dendrite_crystal(seed: int) -> np.ndarray:
    out_dim = 256
    lin = np.linspace(-1.0, 1.0, out_dim, dtype=np.float32)
    xx, yy = np.meshgrid(lin, lin)
    rot = math.radians(15.0)
    rx = xx * math.cos(rot) - yy * math.sin(rot)
    ry = xx * math.sin(rot) + yy * math.cos(rot)
    px, py = fold_hex_sector(rx, ry)

    c60 = 0.5
    s60 = math.sqrt(3.0) * 0.5

    d_core = sd_hex(rx, ry, 0.145)
    d_main = sd_capsule(px, py, 0.0, 0.0, 0.74, 0.0) - (0.044 - 0.018 * np.clip(px / 0.74, 0.0, 1.0))
    d = np.minimum(d_core, d_main)

    branches = [
        (0.22, 0.25, 0.032),
        (0.36, 0.29, 0.030),
        (0.50, 0.22, 0.026),
        (0.62, 0.13, 0.022),
    ]
    for origin_x, length, width in branches:
        bx = origin_x + length * c60
        by = length * s60
        d_br = sd_capsule(px, py, origin_x, 0.0, bx, by) - (
            width * (1.0 - 0.30 * np.clip((px - origin_x) / max(length, 0.05), 0.0, 1.0))
        )
        d = np.minimum(d, d_br)
        if length >= 0.22:
            t_start_x = origin_x + (length * 0.52) * c60
            t_start_y = (length * 0.52) * s60
            d_bud1 = sd_capsule(px, py, t_start_x, t_start_y, t_start_x + 0.085, t_start_y) - 0.018
            d = np.minimum(d, d_bud1)

    d_tip = sd_hex(px - 0.72, py, 0.042)
    d = np.minimum(d, d_tip)

    frost_n = fbm2(xx * 9.0 + 1.5, yy * 9.0 - 2.2, seed, 4)
    d_organic = d + (frost_n - 0.5) * 0.022

    ice_core = np.clip(0.5 - d_organic / 0.048, 0.0, 1.0)
    ice_core = ice_core * ice_core * (3.0 - 2.0 * ice_core)
    pil_core = Image.fromarray((ice_core * 255.0).astype(np.uint8), mode="L")
    halo = np.asarray(pil_core.filter(ImageFilter.GaussianBlur(radius=4.0)), dtype=np.float32) / 255.0
    spine = np.clip(1.0 - np.abs(d) / 0.030, 0.0, 1.0)

    rad = np.sqrt(xx * xx + yy * yy)
    tip_taper = np.clip(1.05 - 0.34 * (rad ** 1.3), 0.55, 1.0)
    combined = np.clip((ice_core * (0.68 + 0.32 * frost_n) + spine * 0.24) * tip_taper + halo * 0.36, 0.0, 1.0)
    border_fade = np.clip((0.90 - rad) / 0.14, 0.0, 1.0)
    out = combined * border_fade
    peak = float(np.max(out))
    if peak > 1e-4:
        out = np.clip(out * (0.94 / peak), 0.0, 1.0)
    return out.astype(np.float32)


def frosted_stellar_plate(seed: int) -> np.ndarray:
    out_dim = 256
    lin = np.linspace(-1.0, 1.0, out_dim, dtype=np.float32)
    xx, yy = np.meshgrid(lin, lin)
    px, py = fold_hex_sector(xx, yy)

    c60 = 0.5
    s60 = math.sqrt(3.0) * 0.5

    d_plate = sd_hex(xx, yy, 0.34)
    d_petal = sd_capsule(px, py, 0.16, 0.0, 0.64, 0.0) - (0.115 - 0.055 * np.clip((px - 0.16) / 0.48, 0.0, 1.0))
    d_wing = sd_capsule(px, py, 0.32, 0.0, 0.32 + 0.21 * c60, 0.21 * s60) - 0.048
    d_outer_hex = sd_hex(px - 0.52, py, 0.10)
    d = np.minimum(np.minimum(d_plate, d_petal), np.minimum(d_wing, d_outer_hex))
    d_hollow = sd_capsule(px, py, 0.16, 0.075, 0.30, 0.145) - 0.040

    frost_n = fbm2(xx * 8.0 - 3.1, yy * 8.0 + 2.4, seed, 4)
    fine_n = fbm2(xx * 16.0 + 5.2, yy * 16.0 - 4.1, seed + 41, 3)

    base = np.clip(0.5 - (d + (frost_n - 0.5) * 0.030) / 0.070, 0.0, 1.0)
    base = base * base * (3.0 - 2.0 * base)
    hollow_cut = np.clip(0.5 - d_hollow / 0.045, 0.0, 1.0) * 0.42
    vein = np.clip(1.0 - sd_capsule(px, py, 0.0, 0.0, 0.68, 0.0) / 0.042, 0.0, 1.0) * 0.32
    density = np.clip(
        (base - hollow_cut * base) * (0.74 + 0.26 * frost_n + 0.14 * (fine_n - 0.5)) + vein * base,
        0.0,
        1.0,
    )

    pil_d = Image.fromarray((density * 255.0).astype(np.uint8), mode="L")
    soft = np.asarray(pil_d.filter(ImageFilter.GaussianBlur(radius=1.8)), dtype=np.float32) / 255.0
    halo = np.asarray(pil_d.filter(ImageFilter.GaussianBlur(radius=4.8)), dtype=np.float32) / 255.0
    rad = np.sqrt(xx * xx + yy * yy)
    tip_taper = np.clip(1.04 - 0.36 * (rad ** 1.35), 0.52, 1.0)
    combined = np.clip(soft * 0.86 * tip_taper + halo * 0.30, 0.0, 1.0)

    border_fade = np.clip((0.90 - rad) / 0.14, 0.0, 1.0)
    out = combined * border_fade
    peak = float(np.max(out))
    if peak > 1e-4:
        out = np.clip(out * (0.94 / peak), 0.0, 1.0)
    return out.astype(np.float32)


def organic_snow_clump(seed: int, puff_specs: list[tuple[float, float, float, float]], softness: float) -> np.ndarray:
    out_dim = 256
    lin = np.linspace(-1.0, 1.0, out_dim, dtype=np.float32)
    xx, yy = np.meshgrid(lin, lin)

    wx = (fbm2(xx * 2.6 + 3.1, yy * 2.6 - 1.7, seed + 11, 4) - 0.5) * 0.34
    wy = (fbm2(xx * 2.6 - 2.4, yy * 2.6 + 4.3, seed + 29, 4) - 0.5) * 0.34
    px = xx + wx
    py = yy + wy

    density = np.zeros((out_dim, out_dim), dtype=np.float32)
    for cx, cy, rad, weight in puff_specs:
        d = np.sqrt((px - cx) ** 2 + (py - cy) ** 2) / max(rad, 1e-4)
        puff = np.clip(1.0 - d * d, 0.0, 1.0) ** softness
        density = np.maximum(density, puff * weight)

    grain = fbm2(xx * 7.5 + 1.2, yy * 7.5 - 2.3, seed + 53, 4)
    sparkle = fbm2(xx * 15.0 - 4.1, yy * 15.0 + 3.7, seed + 89, 3)
    density = density * (0.64 + 0.36 * grain) + (density ** 1.4) * (sparkle - 0.42) * 0.32
    density = np.clip(density, 0.0, 1.0)

    pil_d = Image.fromarray((density * 255.0).astype(np.uint8), mode="L")
    density = np.asarray(pil_d.filter(ImageFilter.GaussianBlur(radius=1.1)), dtype=np.float32) / 255.0
    rad = np.sqrt(xx * xx + yy * yy)
    border_fade = np.clip((0.88 - rad) / 0.16, 0.0, 1.0)
    out = density * border_fade
    peak = float(np.max(out))
    if peak > 1e-4:
        out = np.clip(out * (0.96 / peak), 0.0, 1.0)
    return out.astype(np.float32)


def generate_atlas(out_path: Path) -> None:
    t00 = stellar_dendrite_crystal(seed=73121)
    t10 = frosted_stellar_plate(seed=91807)
    t01 = organic_snow_clump(
        seed=104729,
        puff_specs=[
            (0.00, 0.00, 0.56, 1.00),
            (-0.22, 0.15, 0.38, 0.88),
            (0.24, -0.14, 0.36, 0.84),
            (0.14, 0.24, 0.32, 0.78),
            (-0.16, -0.22, 0.30, 0.74),
        ],
        softness=1.45,
    )
    t11 = organic_snow_clump(
        seed=224737,
        puff_specs=[
            (-0.04, 0.02, 0.46, 0.95),
            (0.26, 0.12, 0.32, 0.82),
            (-0.24, -0.16, 0.34, 0.85),
            (0.08, -0.26, 0.28, 0.72),
            (-0.18, 0.24, 0.26, 0.70),
            (0.28, -0.18, 0.22, 0.62),
        ],
        softness=1.65,
    )

    hi_atlas = np.zeros((512, 512), dtype=np.float32)
    hi_atlas[0:256, 0:256] = t00
    hi_atlas[0:256, 256:512] = t10
    hi_atlas[256:512, 0:256] = t01
    hi_atlas[256:512, 256:512] = t11

    hi_img = Image.fromarray(np.clip(hi_atlas * 255.0, 0, 255).astype(np.uint8), mode="L")
    atlas_256 = hi_img.resize((256, 256), resample=Image.Resampling.LANCZOS)
    white = Image.new("L", (256, 256), 255)
    atlas_rgba = Image.merge("RGBA", (white, white, white, atlas_256))
    out_path.parent.mkdir(parents=True, exist_ok=True)
    atlas_rgba.save(out_path, optimize=True)
    print(f"Generated LGPL snowflake atlas: {out_path} ({out_path.stat().st_size} bytes, 256x256 RGBA)")


if __name__ == "__main__":
    repo_root = Path(__file__).resolve().parent.parent
    generate_atlas(repo_root / "indra" / "newview" / "skins" / "default" / "textures" / "weather_snowflakes_atlas.png")
