#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""lire_bullet.py - Inspecte des données au format de bullet (ChessBoard de bulletformat, 32 octets
par position) lues sur l'entrée standard : quelques positions, puis des statistiques (résultats,
notes, nombre de pièces). Sert à comprendre un jeu de données d'origine inconnue.

    zstd -dc fichier.bullet.bin.zst | head -c 32000000 | python3 lire_bullet.py      # 1 M positions
    … | python3 lire_bullet.py 0 --courbe courbe_uho.txt    # + courbe d'harmonisation (méthode résultat)
    … | python3 lire_bullet.py --texte 200000 > ech.txt     # positions au format de valider.sh
    curl -sL --range 0-50000000 <url .zst> | zstd -dc 2>/dev/null | python3 lire_bullet.py

Format (bulletformat::ChessBoard) : occupation u64, pièces 16 octets (un quartet par case occupée,
dans l'ordre des bits : couleur << 3 | pièce, couleur 0 = camp au trait), note i16 et résultat u8
(0 défaite, 1 nulle, 2 victoire) du point de vue du camp au trait, cases des rois, 3 octets libres.
L'échiquier est vu du camp au trait (retourné quand les Noirs ont le trait) : les FEN affichées
donnent toujours le trait aux « Blancs ».
"""
import math
import struct
import sys

PIECES = "pnbrqk"


def fen(occ, pcs):
    cases = {}
    i = 0
    b = occ
    while b:
        sq = (b & -b).bit_length() - 1
        b &= b - 1
        q = (pcs[i // 2] >> (4 * (i & 1))) & 0xF
        couleur, piece = q >> 3, q & 7
        if piece > 5:
            return None
        cases[sq] = PIECES[piece].upper() if couleur == 0 else PIECES[piece]
        i += 1
    rangs = []
    for r in range(7, -1, -1):
        s, vide = "", 0
        for f in range(8):
            c = cases.get(r * 8 + f)
            if c:
                if vide:
                    s += str(vide)
                    vide = 0
                s += c
            else:
                vide += 1
        rangs.append(s + (str(vide) if vide else ""))
    return "/".join(rangs) + " w - - 0 1", len(cases)


def texte(nombre):
    """Écrit au plus `nombre` positions (réparties dans l'entrée) au format texte de nos données,
    lisible par valider.sh : FEN | note | résultat. L'échiquier étant vu du camp au trait, il est
    écrit « Blancs au trait », note et résultat de leur point de vue (l'évaluation est symétrique)."""
    d = sys.stdin.buffer.read()
    n = len(d) // 32
    pas = max(1, n // nombre)
    for k in range(0, n, pas):
        occ, = struct.unpack_from("<Q", d, 32 * k)
        score, resultat = struct.unpack_from("<hB", d, 32 * k + 24)
        f = fen(occ, d[32 * k + 8: 32 * k + 24])
        if f is None or resultat > 2:
            continue
        print(f"{f[0]} | {score} | {['0.0', '0.5', '1.0'][resultat]}")


def main():
    if "--texte" in sys.argv:
        texte(int(sys.argv[sys.argv.index("--texte") + 1]))
        return
    montrer = int(sys.argv[1]) if len(sys.argv) > 1 and sys.argv[1].isdigit() else 8
    donnees = sys.stdin.buffer.read()
    n = len(donnees) // 32
    if n == 0:
        sys.exit("aucune position lue")
    sortie = None
    if "--courbe" in sys.argv:
        sortie = sys.argv[sys.argv.index("--courbe") + 1]
    res = [0, 0, 0]
    notes = []
    echantillon = []          # (seau, note, résultat 0/½/1), une position sur pas
    pas = max(1, n // 300000)
    pieces = {}
    invalides = 0
    for k in range(n):
        occ, = struct.unpack_from("<Q", donnees, 32 * k)
        pcs = donnees[32 * k + 8: 32 * k + 24]
        score, resultat, ksq, oksq = struct.unpack_from("<hBBB", donnees, 32 * k + 24)
        f = fen(occ, pcs)
        if f is None or resultat > 2 or bin(occ).count("1") > 32:
            invalides += 1
            continue
        res[resultat] += 1
        notes.append(score)
        pieces[f[1]] = pieces.get(f[1], 0) + 1
        if k % pas == 0 and abs(score) < 10000:
            echantillon.append((min(7, max(0, (f[1] - 2) // 4)), score, resultat / 2))
        if k < montrer:
            print(f"{f[0]:<72} note {score:>6}  résultat {['défaite', 'nulle', 'victoire'][resultat]}")
    v = len(notes)
    print(f"\n{n} positions lues, {invalides} invalides (si nombreuses : ce n'est pas ce format)")
    print(f"Résultats (camp au trait) : victoires {100 * res[2] / v:.1f} %, nulles {100 * res[1] / v:.1f} %, "
          f"défaites {100 * res[0] / v:.1f} %")
    a = sorted(abs(x) for x in notes)
    print(f"|note| : médiane {a[v // 2]}, 90 % sous {a[int(v * .9)]}, 99 % sous {a[int(v * .99)]}, max {a[-1]}")
    seuils = [50, 100, 200, 400, 800]
    print("part des |note| sous " + ", ".join(f"{s} : {100 * sum(1 for x in a if x < s) / v:.0f} %" for s in seuils))
    print("pièces sur l'échiquier : " + ", ".join(f"{p}:{100 * c / v:.0f}%" for p, c in sorted(pieces.items())
                                                  if 100 * c / v >= 1))
    echelles(echantillon, sortie)


def perte(paires, k):
    t = 0.0
    for x, r in paires:
        p = 1 / (1 + math.exp(-max(-50.0, min(50.0, x / k))))
        p = min(1 - 1e-6, max(1e-6, p))
        t -= r * math.log(p) + (1 - r) * math.log(1 - p)
    return t / len(paires)


def meilleure_echelle(paires):
    a, b = 30.0, 20000.0
    g = (5 ** 0.5 - 1) / 2
    for _ in range(40):
        c, d = b - g * (b - a), a + g * (b - a)
        if perte(paires, c) < perte(paires, d):
            b = d
        else:
            a = c
    return (a + b) / 2


def echelles(echantillon, sortie):
    """Échelle k qui prédit le mieux le résultat par σ(note / k), en tout et par seau de matériel
    (comme calibrer_leela.py). Avec --courbe, écrit la courbe d'harmonisation « résultat » :
    note harmonisée = note × 154 / k du seau, lisible par binpack harmoniser-bullet."""
    print("\nÉchelle qui prédit le mieux le résultat (k), par seau de matériel :")
    tous = [(x, r) for _, x, r in echantillon]
    kg = meilleure_echelle(tous)
    print(f"  tous : k = {kg:.0f}  (facteur vers notre échelle 154 : {154 / kg:.3f})")
    facteurs = {}
    for b in range(8):
        p = [(x, r) for sb, x, r in echantillon if sb == b]
        if len(p) < 3000:
            facteurs[b] = 154 / kg
            continue
        k = meilleure_echelle(p)
        facteurs[b] = 154 / k
        print(f"  seau {b} ({2 + 4 * b}–{5 + 4 * b} pièces) : k = {k:4.0f}  facteur {154 / k:.3f}  ({len(p)} positions)")
    if sortie:
        with open(sortie, "w") as f:
            f.write("# seau note note_harmonisee (lire_bullet.py, méthode résultat, échelle 154)\n")
            for b in range(8):
                f.write(f"{b} -10000 {-10000 * facteurs[b]:.1f}\n{b} 10000 {10000 * facteurs[b]:.1f}\n")
        print(f"Courbe écrite dans {sortie}")


if __name__ == "__main__":
    main()
