#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# generer_icone_android.py — Icône de l'application Android, la MÊME que sous Windows et Linux :
# le cavalier plein (U+265E) peint en #f8fafc sur fond #1f2937 (voir windows/icone/generer_icone.py).
#
# Produit, dans app/src/main/res :
#  - mipmap-*/ic_launcher_foreground.png : avant-plan de l'icône adaptative (Android 8+). Le
#    canevas fait 108 dp, dont seuls les 72 dp centraux sont sûrs (le lanceur découpe la forme
#    qu'il veut) : le cavalier tient dans ce disque.
#  - mipmap-*/ic_launcher.png et ic_launcher_round.png : icônes classiques (Android 7).
#  - mipmap-anydpi-v26/ic_launcher*.xml : l'icône adaptative elle-même.
#  - drawable-xhdpi/banniere_tv.png : bannière de l'accueil Android TV / Google TV.
#
# Usage :  python3 android/icone/generer_icone_android.py
import os
from PIL import Image, ImageDraw, ImageFont

GLYPHE = "\u265E"
FOND = (31, 41, 55, 255)       # #1f2937
PIECE = (248, 250, 252, 255)   # #f8fafc
POLICES = [
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "C:/Windows/Fonts/seguisym.ttf",
    "/Library/Fonts/Arial Unicode.ttf",
]
DENSITES = {"mdpi": 1, "hdpi": 1.5, "xhdpi": 2, "xxhdpi": 3, "xxxhdpi": 4}
RES = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "app", "src", "main", "res")


def police(taille):
    for chemin in POLICES:
        if os.path.exists(chemin):
            return ImageFont.truetype(chemin, taille)
    raise SystemExit("aucune police avec les glyphes d'échecs (U+265E) n'a été trouvée")


def cavalier(im, cote, ratio):
    """Dessine le cavalier centré, sa hauteur valant ratio × cote."""
    d = ImageDraw.Draw(im)
    f = police(int(cote * ratio))
    b = d.textbbox((0, 0), GLYPHE, font=f)
    d.text(((im.width - (b[2] - b[0])) / 2 - b[0], (im.height - (b[3] - b[1])) / 2 - b[1]),
           GLYPHE, font=f, fill=PIECE)


def avant_plan(n):
    s = n * 4
    im = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    cavalier(im, s, 0.56)   # ~60 dp sur 108 : bien à l'intérieur de la zone sûre de 66 dp
    return im.resize((n, n), Image.LANCZOS)


def classique(n, rond):
    s = n * 4
    im = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    marge = int(s * 0.04)
    if rond:
        d.ellipse([marge, marge, s - 1 - marge, s - 1 - marge], fill=FOND)
        cavalier(im, s, 0.70)
    else:
        d.rounded_rectangle([marge, marge, s - 1 - marge, s - 1 - marge], radius=int(s * 0.20), fill=FOND)
        cavalier(im, s, 0.80)
    return im.resize((n, n), Image.LANCZOS)


if __name__ == "__main__":
    for nom, k in DENSITES.items():
        dossier = os.path.join(RES, "mipmap-" + nom)
        os.makedirs(dossier, exist_ok=True)
        avant_plan(int(108 * k)).save(os.path.join(dossier, "ic_launcher_foreground.png"))
        classique(int(48 * k), False).save(os.path.join(dossier, "ic_launcher.png"))
        classique(int(48 * k), True).save(os.path.join(dossier, "ic_launcher_round.png"))
    adaptatif = os.path.join(RES, "mipmap-anydpi-v26")
    os.makedirs(adaptatif, exist_ok=True)
    xml = """<?xml version="1.0" encoding="utf-8"?>
<!-- Généré par android/icone/generer_icone_android.py : même icône que Windows et Linux. -->
<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">
    <background android:drawable="@color/ic_launcher_background" />
    <foreground android:drawable="@mipmap/ic_launcher_foreground" />
    <monochrome android:drawable="@mipmap/ic_launcher_foreground" />
</adaptive-icon>
"""
    for f in ("ic_launcher.xml", "ic_launcher_round.xml"):
        with open(os.path.join(adaptatif, f), "w", encoding="utf-8") as out:
            out.write(xml)
    # Bannière de l'accueil Android TV / Google TV : 320 × 180 dp, posée en xhdpi (640 × 360).
    ban = Image.new("RGBA", (640 * 2, 360 * 2), FOND)
    d = ImageDraw.Draw(ban)
    f = police(int(360 * 2 * 0.62))
    b = d.textbbox((0, 0), GLYPHE, font=f)
    d.text((int(ban.width * 0.26) - (b[2] - b[0]) / 2 - b[0], (ban.height - (b[3] - b[1])) / 2 - b[1]),
           GLYPHE, font=f, fill=PIECE)
    ft = police(int(360 * 2 * 0.24))
    titre = "Échecs"
    bt = d.textbbox((0, 0), titre, font=ft)
    d.text((int(ban.width * 0.47) - bt[0], (ban.height - (bt[3] - bt[1])) / 2 - bt[1]), titre, font=ft, fill=PIECE)
    dossier = os.path.join(RES, "drawable-xhdpi")
    os.makedirs(dossier, exist_ok=True)
    ban.resize((640, 360), Image.LANCZOS).save(os.path.join(dossier, "banniere_tv.png"))
    print("icônes écrites dans", os.path.normpath(RES))
