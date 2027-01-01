#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
"""Draws the white streaks that a hard wind makes on the sea into channel A of weather_water_foam.png.

The picture is seamless and stands for 120 m along the wind (x) and 40 m across it (y). A place is white where its value
is more than 1 - sqrt(share), so the streaks cover exactly the share of the water that is asked for: the few places with
the highest values are the middle of the strongest streaks. firedodoOceanStreaks in the water shaders reads it.

    python scripts/generate_weather_foam_streaks.py            writes the channel, the other three are left as they are
    python scripts/generate_weather_foam_streaks.py --check    only tells whether the picture holds this pattern
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

import numpy as np
from PIL import Image

PICTURE = Path(__file__).resolve().parents[1] / "indra/newview/skins/default/textures/weather_water_foam.png"
SIZE = 512
ACROSS_M = 40.0
STREAKS = 30


def streak_pattern() -> np.ndarray:
    """The pattern as whole numbers 0..255."""
    along, across = np.meshgrid((np.arange(SIZE) + 0.5) / SIZE, (np.arange(SIZE) + 0.5) / SIZE)
    dice = np.random.default_rng(20)

    def curve(first: int, last: int) -> np.ndarray:
        """A slow curve along the streaks that ends where it began."""
        return sum(
            dice.normal() / k**0.8 * np.sin(2.0 * np.pi * (k * along + dice.random())) for k in range(first, last + 1)
        )

    def noise(high_along: float, high_across: float, slope: float, seed: int) -> np.ndarray:
        """Seamless noise, drawn out along the streaks when high_along is lower than high_across."""
        waves = np.fft.fft2(np.random.default_rng(seed).normal(size=(SIZE, SIZE)))
        steps = np.abs(np.fft.fftfreq(SIZE, 1 / SIZE))
        k = np.hypot(steps[None, :] / high_along, steps[:, None] / high_across)
        out = np.real(np.fft.ifft2(waves * np.where(k > 0, np.exp(-k * k), 0) / np.maximum(k, 0.12) ** slope))
        return (out - out.mean()) / out.std()

    foam = np.zeros((SIZE, SIZE))
    for i in range(STREAKS):
        middle = (i + dice.random() * 0.9) / STREAKS + curve(1, 4) * dice.uniform(0.006, 0.014)
        strong = dice.random() ** 1.6
        width = (0.07 + 0.10 * strong) / ACROSS_M * (1.0 + 0.35 * np.tanh(curve(2, 9)))
        here = np.clip(0.62 + 0.55 * curve(1, 5), 0.0, 1.25)
        away = (across - middle + 0.5) % 1.0 - 0.5
        foam = np.maximum(
            foam, (0.45 + 0.55 * strong) * here * np.exp(-((away / np.maximum(width, 0.03 / ACROSS_M)) ** 2))
        )
        if strong > 0.3:  # thinner ones beside it
            for side in (-1, 1):
                beside = away - side * (dice.uniform(0.25, 0.7) / ACROSS_M) * (1.0 + 0.4 * np.tanh(curve(1, 6)))
                parts = np.clip(0.5 + 0.7 * curve(2, 9), 0.0, 1.0)
                foam = np.maximum(foam, 0.55 * strong * here * parts * np.exp(-((beside / (0.05 / ACROSS_M)) ** 2)))
    ragged = noise(70, 150, 0.6, 3)
    fine = noise(170, 190, 0.3, 5)
    foam = foam * (1.0 + 0.30 * ragged + 0.16 * fine) + 0.05 * ragged + 0.02 * fine + 0.06 * noise(10, 30, 1.0, 7)

    # Only the order counts: the share of the places that lie below this one
    below = np.empty(SIZE * SIZE)
    below[np.argsort(foam.ravel(), kind="stable")] = (np.arange(SIZE * SIZE) + 0.5) / (SIZE * SIZE)
    return np.round((1.0 - np.sqrt(1.0 - below)) * 255.0).astype(np.uint8).reshape(SIZE, SIZE)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", help="do not write anything")
    only_check = parser.parse_args().check
    picture = np.array(Image.open(PICTURE).convert("RGBA"))
    pattern = streak_pattern()
    if only_check:
        # Another version of numpy may round a few places differently.
        same = float((np.abs(picture[..., 3].astype(int) - pattern) <= 1).mean())
        print(f"{same:.2%} of {PICTURE.name} holds the pattern")
        return 0 if same > 0.999 else 1
    picture[..., 3] = pattern
    Image.fromarray(picture, "RGBA").save(PICTURE, optimize=True)
    print(f"wrote {PICTURE}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
