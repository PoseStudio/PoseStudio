# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
# Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
"""Writes PoseStudio's STOCK COLOR LUTS: the `.cube` tables the Render window's Post Processing
tab lists under Color LUT (resources/assets/LUTs/PoseStudio, installed as Built-In/LUTs).

    python tools/luts/make_stock_luts.py [<folder>] [--size N]

Every table is MADE HERE, from the formulas below — no table of anybody else's is copied — so the
set is PoseStudio's own to give away (CC0: the folder's license.txt, which this script writes
too). A look is a function of a DISPLAY color (sRGB-encoded, 0..1 a channel), which is what the
application looks up in a LUT: the picture as it is shown, after the tone map.

To add a look: write its function, add it to LOOKS, run the script, commit the new file.
"""

import math
import os
import sys

SIZE = 25  # lattice points a side: 15,625 rows, about 400 KB a table


def clamp(x, low=0.0, high=1.0):
    return low if x < low else high if x > high else x


def luma(c):
    return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]


def mix(a, b, t):
    return a + (b - a) * t


def mix3(a, b, t):
    return [mix(a[i], b[i], t) for i in range(3)]


def scurve(x, strength):
    """A contrast curve about the middle grey: strength 0 is the identity."""
    k = 2.0 ** strength
    x = clamp(x)
    return 0.5 * (2.0 * x) ** k if x < 0.5 else 1.0 - 0.5 * (2.0 * (1.0 - x)) ** k


def saturate(c, amount):
    y = luma(c)
    return [y + (ch - y) * amount for ch in c]


def levels(x, black, white):
    """The tones laid between a lifted black and a lowered white."""
    return black + (white - black) * x


def split_tone(c, shadow, highlight, amount):
    """A tint in the shadows and another in the highlights, each by its distance from grey."""
    y = luma(c)
    out = []
    for i in range(3):
        s = (shadow[i] - luma(shadow)) * (1.0 - y) ** 2
        h = (highlight[i] - luma(highlight)) * y ** 2
        out.append(c[i] + amount * (s + h))
    return out


def finish(c):
    return [clamp(ch) for ch in c]


# ---- The looks ---------------------------------------------------------------------------------

def warm_film(c):
    c = [scurve(ch, 0.18) for ch in c]
    c = split_tone(c, (0.20, 0.42, 0.50), (1.00, 0.82, 0.58), 0.22)
    c = saturate(c, 0.92)
    return finish([levels(ch, 0.025, 0.985) for ch in c])


def cool_film(c):
    c = [scurve(ch, 0.15) for ch in c]
    c = split_tone(c, (0.22, 0.34, 0.60), (0.78, 0.92, 1.00), 0.20)
    c = saturate(c, 0.90)
    return finish([levels(ch, 0.02, 0.99) for ch in c])


def teal_and_orange(c):
    c = [scurve(ch, 0.22) for ch in c]
    c = split_tone(c, (0.05, 0.50, 0.55), (1.00, 0.62, 0.25), 0.34)
    return finish(saturate(c, 1.08))


def bleach_bypass(c):
    y = luma(c)
    c = saturate(c, 0.45)
    # The silver left in the film: the picture's own lightness laid over it (an overlay blend).
    out = []
    for ch in c:
        over = 2.0 * ch * y if ch < 0.5 else 1.0 - 2.0 * (1.0 - ch) * (1.0 - y)
        out.append(mix(ch, over, 0.75))
    return finish([scurve(ch, 0.12) for ch in out])


def sepia(c):
    y = scurve(luma(c), 0.10)
    tone = (1.07 * y + 0.02, 0.95 * y + 0.01, 0.74 * y)
    return finish(tone)


def black_and_white(c):
    y = luma(c)
    return finish([y, y, y])


def black_and_white_contrast(c):
    # A red filter's weighting (skies darken, skin lightens), then a strong curve.
    y = scurve(0.45 * c[0] + 0.45 * c[1] + 0.10 * c[2], 0.55)
    return finish([y, y, y])


def faded(c):
    c = saturate(c, 0.72)
    c = [levels(ch, 0.09, 0.93) for ch in c]
    return finish(split_tone(c, (0.30, 0.36, 0.52), (0.98, 0.94, 0.80), 0.12))


def cross_process(c):
    r = scurve(c[0], 0.45)
    g = clamp(c[1]) ** 0.88
    b = 0.5 + (c[2] - 0.5) * 0.62  # the blue flattened toward grey: yellow highlights, blue shadows
    return finish(saturate([r, g * 1.02, b + 0.02], 1.10))


def vintage(c):
    c = [scurve(ch, 0.08) for ch in c]
    c = split_tone(c, (0.48, 0.28, 0.55), (1.00, 0.90, 0.55), 0.26)
    c = saturate(c, 0.78)
    return finish([levels(ch, 0.06, 0.96) for ch in c])


def moonlight(c):
    # Day for night: darker, the reds given up, a blue cast.
    y = luma(c)
    c = saturate(c, 0.55)
    c = [c[0] * 0.62, c[1] * 0.80, c[2] * 1.02]
    c = [ch * (0.55 + 0.25 * y) for ch in c]
    return finish([scurve(ch, 0.12) for ch in c])


def vivid(c):
    c = [scurve(ch, 0.20) for ch in c]
    return finish(saturate(c, 1.30))


def golden_hour(c):
    c = split_tone(c, (0.55, 0.36, 0.30), (1.00, 0.80, 0.45), 0.30)
    c = [c[0] * 1.03, c[1], c[2] * 0.94]
    return finish(saturate([scurve(ch, 0.10) for ch in c], 1.06))


LOOKS = [
    ("Warm Film", warm_film),
    ("Cool Film", cool_film),
    ("Teal and Orange", teal_and_orange),
    ("Golden Hour", golden_hour),
    ("Vivid", vivid),
    ("Faded", faded),
    ("Vintage", vintage),
    ("Cross Process", cross_process),
    ("Bleach Bypass", bleach_bypass),
    ("Moonlight", moonlight),
    ("Sepia", sepia),
    ("Black and White", black_and_white),
    ("Black and White Contrast", black_and_white_contrast),
]

LICENSE = """PoseStudio's stock color LUTs

Every .cube file in this folder was made by PoseStudio's own tool, tools/luts/make_stock_luts.py,
from the formulas in that file. No table of anybody else's is copied here.

To the extent possible under law, PoseFoundation LLC has waived all copyright and related or
neighboring rights to these files (CC0 1.0 Universal):
https://creativecommons.org/publicdomain/zero/1.0/

Use them in any picture, change them, pass them on.
"""


def write_cube(path, title, look, size):
    rows = ['TITLE "%s"' % title, "# Made by PoseStudio (tools/luts/make_stock_luts.py). CC0 1.0.", "LUT_3D_SIZE %d" % size, ""]
    last = size - 1
    for b in range(size):
        for g in range(size):
            for r in range(size):  # red changes fastest: the .cube order
                out = look([r / last, g / last, b / last])
                rows.append("%.5f %.5f %.5f" % (out[0], out[1], out[2]))
    with open(path, "w", newline="\n") as handle:
        handle.write("\n".join(rows) + "\n")


def main(argv):
    size = SIZE
    folder = None
    args = list(argv[1:])
    while args:
        arg = args.pop(0)
        if arg == "--size" and args:
            size = int(args.pop(0))
        elif arg in ("-h", "--help"):
            print(__doc__)
            return 0
        else:
            folder = arg
    if folder is None:
        here = os.path.dirname(os.path.abspath(__file__))
        folder = os.path.join(here, "..", "..", "resources", "assets", "LUTs", "PoseStudio")
    os.makedirs(folder, exist_ok=True)
    for title, look in LOOKS:
        write_cube(os.path.join(folder, title + ".cube"), title, look, size)
        print("wrote", title + ".cube")
    with open(os.path.join(folder, "license.txt"), "w", newline="\n") as handle:
        handle.write(LICENSE)
    assert all(math.isfinite(v) for v in black_and_white([0.3, 0.6, 0.9]))
    print("%d tables of %d points a side in %s" % (len(LOOKS), size, os.path.normpath(folder)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
