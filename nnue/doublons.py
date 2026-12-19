#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""
doublons.py - Mesure les positions en double dans un fichier au format de bullet (32 octets par
position) : on lit les N premières positions (le fichier étant mélangé, c'est un échantillon de
tout le fichier) et on compte celles dont l'échiquier (occupation + pièces, camp au trait compris
puisque l'échiquier est vu du camp au trait) apparaît plusieurs fois.

    python3 doublons.py donnees/grand.data 50000000
    python3 doublons.py ~/leela_nouveau/a2404/melange_corr.data 50000000

Sur un échantillon, le taux de doublons croît avec sa taille (une position fréquente a plus de
chances d'être tirée deux fois) : comparer des fichiers avec le même N. Affiche aussi les
positions les plus répétées (en général des positions d'ouverture, inévitables et sans danger).
Mémoire : environ 40 octets par position (2 Go pour 50 M).
"""
import sys

import numpy as np

sys.path.insert(0, __import__("os").path.dirname(__file__))
from lire_bullet import fen  # noqa: E402


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    chemin = sys.argv[1]
    n = int(sys.argv[2]) if len(sys.argv) > 2 else 20_000_000
    d = np.fromfile(chemin, dtype=np.uint8, count=32 * n).reshape(-1, 32)
    n = len(d)
    # Échiquier = octets 0 à 23 (occupation u64 + 16 octets de pièces) → trois u64
    t = d[:, :24].copy().view(np.uint64).reshape(-1, 3)
    cle = t[:, 0] * np.uint64(0x9E3779B97F4A7C15) ^ t[:, 1] * np.uint64(0xC2B2AE3D27D4EB4F) ^ t[:, 2]
    uniques, inverse, comptes = np.unique(cle, return_inverse=True, return_counts=True)
    doubles = n - len(uniques)
    print(f"{chemin}")
    print(f"  positions lues          : {n:,}".replace(",", " "))
    print(f"  positions distinctes    : {len(uniques):,}".replace(",", " "))
    print(f"  en trop (doublons)      : {doubles:,}  ({100 * doubles / n:.2f} %)".replace(",", " "))
    for seuil in (2, 10, 100, 1000):
        k = int((comptes >= seuil).sum())
        part = comptes[comptes >= seuil].sum()
        print(f"  vues ≥ {seuil:>4} fois        : {k:,} positions, {100 * part / n:.2f} % de l'échantillon"
              .replace(",", " "))
    print("  les plus répétées :")
    ordre = np.argsort(-comptes)[:8]
    premiere = {}
    for i in ordre:
        premiere[i] = int(np.argmax(inverse == i))
    for i in ordre:
        j = premiere[i]
        occ = int(t[j, 0])
        f = fen(occ, bytes(d[j, 8:24]))
        print(f"    {comptes[i]:>8} ×  {f[0] if f else '?'}")


if __name__ == "__main__":
    main()
