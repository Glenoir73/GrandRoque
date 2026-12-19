#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# generer_icone.py — Fabrique windows/echecs.ico a partir du glyphe de cavalier.
#
# POURQUOI UN SCRIPT PLUTOT QU'UN FICHIER BINAIRE OPAQUE
# L'icone fait partie du code : on doit pouvoir la relire, la corriger et la regenerer. Ce
# script tient dans une page, ne depend que de Pillow, et documente les choix faits.
#
# CHOIX
#  - Le cavalier (U+265E) plutot que le roi ou la dame : c'est la piece qui reste
#    reconnaissable en 16 pixels, la ou une couronne devient une tache.
#  - Le glyphe PLEIN (piece noire) sert de silhouette, puis il est peint en clair sur fond
#    sombre : une silhouette resiste a la reduction, un contour fin non.
#  - Les couleurs sont celles de l'application : fond #1f2937 (le trait des pieces blanches)
#    et piece #f8fafc (leur remplissage). L'icone et le damier parlent la meme langue.
#  - Chaque taille est rendue SEPAREMENT, a quatre fois la resolution puis reduite. Reduire
#    une seule grande image jusqu'a 16 pixels donne une bouillie ; rendre a chaque taille
#    permet d'ajuster l'echelle et l'arrondi aux petites tailles, ou chaque pixel compte.
#
# Usage :  python3 generer_icone.py          (ecrit ../echecs.ico)
import io
import os
import struct
from PIL import Image, ImageDraw, ImageFont

GLYPHE = "\u265E"                       # cavalier plein
FOND   = (31, 41, 55, 255)              # #1f2937
PIECE  = (248, 250, 252, 255)           # #f8fafc

# Polices candidates : DejaVu sous Linux, Segoe UI Symbol sous Windows.
POLICES = [
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "C:/Windows/Fonts/seguisym.ttf",
    "/Library/Fonts/Arial Unicode.ttf",
]

# Tailles stockees dans le .ico. Windows pioche la plus proche : 16 pour la barre de titre,
# 32 pour la barre des taches, 256 pour les grandes vignettes de l'Explorateur.
TAILLES = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]


def police(taille):
    for chemin in POLICES:
        if os.path.exists(chemin):
            return ImageFont.truetype(chemin, taille)
    raise SystemExit("aucune police avec les glyphes d'echecs (U+265E) n'a ete trouvee")


def rendre(n):
    # Sous 32 pixels : glyphe un peu plus petit et coins moins arrondis. L'arrondi mange des
    # pixels qui manquent ensuite a la silhouette, et un bord trop proche la fait deborder.
    ratio, rayon = (0.82, 0.14) if n < 32 else (0.88, 0.20)
    s = n * 4
    im = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([0, 0, s - 1, s - 1], radius=int(s * rayon), fill=FOND)
    f = police(int(s * ratio))
    b = d.textbbox((0, 0), GLYPHE, font=f)
    d.text(((s - (b[2] - b[0])) / 2 - b[0], (s - (b[3] - b[1])) / 2 - b[1]),
           GLYPHE, font=f, fill=PIECE)
    return im.resize((n, n), Image.LANCZOS)


def charge_utile(image, n):
    """Octets a stocker dans le .ico pour une taille donnee.

    CONVENTION WINDOWS : un DIB (dit « BMP ») sous 256 pixels, un PNG pour 256. Les deux sont
    acceptes depuis Vista, mais ce decoupage est celui qu'ecrivent les outils de reference, et
    tous les chemins d'affichage de l'Explorateur savent le lire. Tout en PNG passerait sous
    Windows 10 sans rien gagner ; tout en DIB pesserait 400 Kio au lieu de 160, la vignette
    256 etant alors stockee crue.

    Astuce pour le DIB : plutot que de construire a la main l'en-tete a hauteur doublee et son
    masque de transparence, on demande a Pillow un .ico d'UNE seule taille au format bmp, puis
    on en retire les 22 octets d'en-tete pour ne garder que la charge utile.
    """
    tampon = io.BytesIO()
    if n == 256:
        image.save(tampon, format="PNG")
        return tampon.getvalue()
    image.save(tampon, format="ICO", sizes=[(n, n)], bitmap_format="bmp")
    return tampon.getvalue()[22:]


if __name__ == "__main__":
    sortie = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "echecs.ico")
    charges = [charge_utile(rendre(n), n) for n in TAILLES]

    # Repertoire : 6 octets d'en-tete, puis 16 octets par image ; les donnees suivent.
    decalage = 6 + 16 * len(TAILLES)
    repertoire = struct.pack("<HHH", 0, 1, len(TAILLES))   # reserve, type 1 = icone, nombre
    for n, charge in zip(TAILLES, charges):
        octet = 0 if n == 256 else n                       # 256 se code par un zero
        repertoire += struct.pack("<BBBBHHII", octet, octet, 0, 0, 1, 32,
                                  len(charge), decalage)
        decalage += len(charge)

    with open(sortie, "wb") as f:
        f.write(repertoire)
        for charge in charges:
            f.write(charge)
    print("ecrit :", os.path.normpath(sortie),
          f"({os.path.getsize(sortie)} octets, {len(TAILLES)} tailles)")
