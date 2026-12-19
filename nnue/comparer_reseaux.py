#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""comparer_reseaux.py - Compare l'évaluation statique de deux réseaux sur les mêmes positions :
même échelle ? même sens ? où divergent-ils ? (diagnostic quand un réseau meilleur en validation
joue moins bien : notes plus prudentes ou plus grandes dans les positions déséquilibrées, etc.)

    python3 comparer_reseaux.py <positions.txt> <reseau_A.bin> <reseau_B.bin> [N]
    python3 comparer_reseaux.py validation.txt reseaux/echecs1024x8k8-grand400.bin \\
        entrainement/checkpoints/p1536-190/quantised.bin 20000

Positions : « FEN | note | résultat » (validation.txt…) ou une FEN par ligne ; N premières.
Évaluations par test_nnue --fen (compilé ici depuis core/), point de vue des Blancs, sans
fenêtre. Affiche, par classe de |note de A| : nombre, moyenne |A|, moyenne |B|, pente B/A
(moindres carrés), écart moyen |B − A|, accord du signe ; puis le même tableau contre la note de
référence du fichier (si présente), et l'erreur des deux réseaux côte à côte par tranche fine de
|note de référence| (positions équilibrées ou déséquilibrées : où chaque réseau est le meilleur).
"""
import os
import subprocess
import sys
import tempfile

ICI = os.path.dirname(os.path.abspath(__file__))


def compiler():
    e = os.path.join(ICI, "..", "core", "engine")
    sortie = os.path.join(tempfile.mkdtemp(), "test_nnue")
    sources = [os.path.join(ICI, "..", "core", "tests", "test_nnue.cpp")] + [
        os.path.join(e, f + ".cpp") for f in ("bitboard", "magic", "board", "movegen", "zobrist", "eval", "search", "book", "nnue")]
    drapeaux = ["-mavx2", "-mbmi2", "-mpopcnt"] if b"avx2" in open("/proc/cpuinfo", "rb").read() else []
    subprocess.run(["g++", "-std=c++17", "-O2", *drapeaux, "-o", sortie, *sources], check=True)
    return sortie


def evaluer(exe, reseau, fens):
    r = subprocess.run([exe, reseau, "154", "--fen"], input="\n".join(fens) + "\n", capture_output=True, text=True, check=True)
    v = [int(x) for x in r.stdout.split()]
    if len(v) != len(fens):
        sys.exit(f"{reseau} : {len(v)} évaluations pour {len(fens)} positions\n{r.stderr[-500:]}")
    return v


def tableau(titre, a, b, nom_a, nom_b):
    classes = [(0, 100), (100, 300), (300, 700), (700, 100000)]
    print(f"\n{titre}")
    print(f"  {'|' + nom_a + '|':>14} {'n':>7} {'moy |' + nom_a + '|':>12} {'moy |' + nom_b + '|':>12} {'pente':>7} {'écart':>7} {'signe':>7}")
    for lo, hi in classes + [(0, 100000)]:
        idx = [i for i in range(len(a)) if lo <= abs(a[i]) < hi]
        if not idx:
            continue
        xa = [a[i] for i in idx]
        xb = [b[i] for i in idx]
        sxx = sum(x * x for x in xa) or 1
        pente = sum(x * y for x, y in zip(xa, xb)) / sxx
        ecart = sum(abs(x - y) for x, y in zip(xa, xb)) / len(idx)
        signe = sum(1 for x, y in zip(xa, xb) if (x > 0) == (y > 0)) / len(idx)
        nom = "tous" if hi == 100000 and lo == 0 else f"{lo}-{hi if hi < 100000 else '∞'}"
        print(f"  {nom:>14} {len(idx):7d} {sum(map(abs, xa)) / len(idx):12.0f} {sum(map(abs, xb)) / len(idx):12.0f} "
              f"{pente:7.3f} {ecart:7.0f} {100 * signe:6.1f}%")


def erreurs_par_tranche(ref, a, b, nom_a, nom_b):
    """Erreur moyenne |réseau − référence| des deux réseaux, par tranche de |référence|."""
    bornes = [0, 50, 100, 200, 300, 500, 800, 1200, 10 ** 9]
    print(f"\nErreur contre la note du fichier, par tranche de |réf| (cp ; « mieux » : réseau "
          f"à l'erreur la plus basse, écart relatif)")
    print(f"  {'|réf|':>10} {'n':>8} {'%':>6} {'err ' + nom_a:>9} {'err ' + nom_b:>9} {'B − A':>7} {'mieux':>12}"
          f" {'signe ' + nom_a:>9} {'signe ' + nom_b:>9}")
    for lo, hi in list(zip(bornes, bornes[1:])) + [(0, 10 ** 9)]:
        idx = [i for i in range(len(ref)) if lo <= abs(ref[i]) < hi]
        if not idx:
            continue
        ea = sum(abs(a[i] - ref[i]) for i in idx) / len(idx)
        eb = sum(abs(b[i] - ref[i]) for i in idx) / len(idx)
        # accord du signe, hors positions où la référence est presque nulle
        sig = [i for i in idx if abs(ref[i]) >= 20]
        sa = 100 * sum(1 for i in sig if (a[i] > 0) == (ref[i] > 0)) / len(sig) if sig else float("nan")
        sb = 100 * sum(1 for i in sig if (b[i] > 0) == (ref[i] > 0)) / len(sig) if sig else float("nan")
        mieux = f"{nom_b} {100 * (ea - eb) / ea:+.0f} %" if eb < ea else f"{nom_a} {100 * (eb - ea) / eb:+.0f} %"
        nom = "toutes" if (lo, hi) == (0, 10 ** 9) else f"{lo}-{hi if hi < 10 ** 9 else '∞'}"
        print(f"  {nom:>10} {len(idx):8d} {100 * len(idx) / len(ref):5.1f}% {ea:9.1f} {eb:9.1f} {eb - ea:+7.1f} "
              f"{mieux:>12} {sa:8.1f}% {sb:8.1f}%")


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    positions, ra, rb = sys.argv[1], sys.argv[2], sys.argv[3]
    n = int(sys.argv[4]) if len(sys.argv) > 4 else 20000
    fens, notes = [], []
    for ligne in open(positions):
        champs = [c.strip() for c in ligne.split("|")]
        if not champs[0]:
            continue
        fens.append(champs[0])
        notes.append(int(float(champs[1])) if len(champs) > 1 and champs[1] else None)
        if len(fens) >= n:
            break
    exe = compiler()
    a = evaluer(exe, ra, fens)
    b = evaluer(exe, rb, fens)
    tableau("B contre A (point de vue des Blancs)", a, b, "A", "B")
    if all(x is not None for x in notes):
        ref = notes   # notes du fichier : point de vue des Blancs, comme test_nnue
        tableau("A contre la note du fichier", ref, a, "réf", "A")
        tableau("B contre la note du fichier", ref, b, "réf", "B")
        erreurs_par_tranche(ref, a, b, "A", "B")


if __name__ == "__main__":
    main()
