#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Cumule plusieurs tests (même paire de moteurs, mêmes réglages) et refait le SPRT sur l'ensemble.

    ./cumuler_sprt.py resultats_tests/regle50.log resultats_tests/regle50b.log [--elo0 0 --elo1 3]

Lit la dernière ligne « Games: N, Wins: W, Losses: L, Draws: D » de chaque journal, additionne,
et affiche l'Elo (± 95 %) et le LLR du SPRT logistique (approximation trinomiale, celle de
Fishtest ; fastchess compte par paires de parties, ce qui donne un LLR un peu plus grand :
0,87 contre 0,65 ici sur regle50). Bornes du SPRT, comme fastchess (alpha 0,05, beta 0,1) :
−2,25 et 2,89. Approximation un peu prudente : un H1 ici est un H1 pour fastchess.
"""
import argparse
import math
import re
import sys


def lire(chemin):
    w = l = d = None
    for ligne in open(chemin, encoding="utf-8", errors="replace"):
        m = re.search(r"Games: (\d+), Wins: (\d+), Losses: (\d+), Draws: (\d+)", ligne)
        if m:
            _, w, l, d = map(int, m.groups())
    if w is None:
        sys.exit(f"{chemin} : aucune ligne « Games: … »")
    return w, l, d


def score_elo(elo):
    return 1 / (1 + 10 ** (-elo / 400))


def main():
    a = argparse.ArgumentParser()
    a.add_argument("journaux", nargs="+")
    a.add_argument("--elo0", type=float, default=0.0)
    a.add_argument("--elo1", type=float, default=3.0)
    args = a.parse_args()

    W = L = D = 0
    for j in args.journaux:
        w, l, d = lire(j)
        print(f"{j} : {w + l + d} parties (+{w} ={d} −{l})")
        W, L, D = W + w, L + l, D + d
    n = W + L + D
    s = (W + D / 2) / n
    var = (W * (1 - s) ** 2 + L * s ** 2 + D * (0.5 - s) ** 2) / n
    elo = -400 * math.log10(1 / s - 1)
    # ± 95 % sur l'Elo, par la dérivée de la courbe logistique
    ds = 1.96 * math.sqrt(var / n)
    marge = 400 / math.log(10) * ds / (s * (1 - s))
    s0, s1 = score_elo(args.elo0), score_elo(args.elo1)
    llr = n * (s1 - s0) * (2 * s - s0 - s1) / (2 * var)
    bas, haut = math.log(0.1 / 0.95), math.log(0.9 / 0.05)
    verdict = "H1 (gain prouvé)" if llr >= haut else "H0 (rejeté)" if llr <= bas else "en cours"
    print(f"\nTotal : {n} parties (+{W} ={D} −{L}), score {100 * s:.2f} %")
    print(f"Elo : {elo:+.2f} ± {marge:.2f}")
    print(f"LLR [{args.elo0:g}, {args.elo1:g}] : {llr:.2f} (bornes {bas:.2f} ; {haut:.2f}) → {verdict}")


if __name__ == "__main__":
    main()
