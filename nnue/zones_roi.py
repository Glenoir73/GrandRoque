#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""
zones_roi.py - Répartition des positions d'un fichier au format de bullet entre les zones (seaux)
de roi de l'architecture k8 ou k4, pour vérifier que chaque zone reçoit assez de données.

    python3 zones_roi.py donnees/grand.data            # 1 000 000 de positions, zones k8
    python3 zones_roi.py donnees/grand.data 2000000 k4

Chaque position compte deux fois, comme à l'entraînement : une fois pour l'accumulateur du camp au
trait (zone de son roi), une fois pour celui de l'adversaire (zone de son roi, vu de son côté).
Le fichier étant mélangé, ses N premières positions sont un échantillon de tout le fichier.
Les dispositions sont celles de entrainement/src/lib.rs (DISPOSITION_ROI8 / ROI4) : cases a–d
de la moitié du roi, les colonnes e–h ramenées en d–a par symétrie.
"""
import sys

ROI8 = [0, 0, 1, 2,  3, 3, 4, 4,  5, 5, 5, 5,  5, 5, 5, 5,
        6, 6, 6, 6,  6, 6, 6, 6,  7, 7, 7, 7,  7, 7, 7, 7]
ROI4 = [0, 0, 0, 1,  2, 2, 2, 2] + [3] * 24
NOMS8 = ["rangée 1, a–b (petit roque, coin)", "rangée 1, c (grand roque, f1)",
         "rangée 1, d (centre : d1, e1)", "rangée 2, a–b", "rangée 2, c–d",
         "rangées 3–4", "rangées 5–6", "rangées 7–8"]
NOMS4 = ["rangée 1, a–c", "rangée 1, d", "rangée 2", "rangées 3–8"]
ROI, BLANC, NOIR = 5, 0, 1


def zone(sq, dispo):
    rang, col = sq >> 3, sq & 7
    if col >= 4:
        col = 7 - col
    return dispo[rang * 4 + col]


def rois(occ, pcs):
    """Cases des deux rois (camp au trait, adversaire), échiquier vu du camp au trait."""
    moi = lui = None
    i = 0
    b = occ
    while b:
        sq = (b & -b).bit_length() - 1
        b &= b - 1
        q = (pcs[i >> 1] >> (4 * (i & 1))) & 0xF
        if q & 7 == ROI:
            if q >> 3 == BLANC:
                moi = sq
            else:
                lui = sq
        i += 1
    return moi, lui


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    chemin = sys.argv[1]
    n = int(sys.argv[2]) if len(sys.argv) > 2 else 1_000_000
    k4 = len(sys.argv) > 3 and sys.argv[3] == "k4"
    dispo, noms = (ROI4, NOMS4) if k4 else (ROI8, NOMS8)
    with open(chemin, "rb") as f:
        d = f.read(32 * n)
    n = len(d) // 32
    cpt = [0] * len(noms)
    croise = [[0] * len(noms) for _ in noms]
    lues = 0
    for k in range(n):
        o = 32 * k
        occ = int.from_bytes(d[o:o + 8], "little")
        moi, lui = rois(occ, d[o + 8:o + 24])
        if moi is None or lui is None:
            continue
        a = zone(moi, dispo)
        b = zone(lui ^ 56, dispo)        # roi adverse vu de son propre camp
        cpt[a] += 1
        cpt[b] += 1
        croise[a][b] += 1
        lues += 1
    total = 2 * lues
    print(f"{chemin} : {lues:,} positions lues, {total:,} accumulateurs".replace(",", " "))
    print(f"{'zone':<5}{'part':>8}   {'accumulateurs, grand.data':>26}   description")
    for z, c in enumerate(cpt):
        print(f"{z:<5}{100 * c / total:>7.2f} %   {c / total * 2 * 4.92:>22.2f} Md   {noms[z]}")
    print("\nCouples (zone du camp au trait × zone de l'adversaire), en % des positions :")
    print("      " + "".join(f"{z:>7}" for z in range(len(noms))))
    for a in range(len(noms)):
        print(f"{a:>5} " + "".join(f"{100 * croise[a][b] / lues:>7.2f}" for b in range(len(noms))))


if __name__ == "__main__":
    main()
