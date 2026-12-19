#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# generer_icones_web.py — Icônes de la version web installable (PWA), les MÊMES que sous Windows,
# Linux et Android : le cavalier plein (U+265E) en #f8fafc sur fond #1f2937.
#
#  icon-192.png, icon-512.png   : coins arrondis, pour les navigateurs et les bureaux
#  maskable-512.png             : fond plein, cavalier dans la zone sûre (Android découpe la forme)
#  apple-touch-icon.png (180)   : fond plein, sans transparence (iOS arrondit lui-même)
#
# Usage :  python3 web/icones/generer_icones_web.py
import os
from PIL import Image, ImageDraw, ImageFont

ICI = os.path.dirname(os.path.abspath(__file__))
GLYPHE = "\u265E"
FOND = (31, 41, 55, 255)
PIECE = (248, 250, 252, 255)
POLICES = ["/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "C:/Windows/Fonts/seguisym.ttf",
           "/Library/Fonts/Arial Unicode.ttf"]

def police(t):
    for p in POLICES:
        if os.path.exists(p):
            return ImageFont.truetype(p, t)
    raise SystemExit("aucune police avec les glyphes d'échecs (U+265E)")

def icone(n, arrondi, ratio):
    s = n * 4
    im = Image.new("RGBA", (s, s), (0, 0, 0, 0) if arrondi else FOND)
    d = ImageDraw.Draw(im)
    if arrondi:
        d.rounded_rectangle([0, 0, s - 1, s - 1], radius=int(s * 0.20), fill=FOND)
    f = police(int(s * ratio))
    b = d.textbbox((0, 0), GLYPHE, font=f)
    d.text(((s - (b[2] - b[0])) / 2 - b[0], (s - (b[3] - b[1])) / 2 - b[1]), GLYPHE, font=f, fill=PIECE)
    return im.resize((n, n), Image.LANCZOS)

if __name__ == "__main__":
    icone(192, True, 0.80).save(os.path.join(ICI, "icon-192.png"))
    icone(512, True, 0.80).save(os.path.join(ICI, "icon-512.png"))
    icone(512, False, 0.56).save(os.path.join(ICI, "maskable-512.png"))
    icone(180, False, 0.72).convert("RGB").save(os.path.join(ICI, "apple-touch-icon.png"))
    print("icônes écrites dans", ICI)
