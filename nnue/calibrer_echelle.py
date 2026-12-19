#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""
calibrer_echelle.py - Trouve l'échelle (SCALE) qui rend la note de Stockfish cohérente avec les
résultats des parties.

L'entraînement compare deux choses exprimées comme un score attendu entre 0 et 1 :
    - le résultat de la partie : 1, 0,5 ou 0 ;
    - la note convertie : sigmoïde(note / SCALE).
Si SCALE est mal choisie, les deux se contredisent (par exemple une note de +4 pions convertie
en 73 % de chances alors que ces positions sont gagnées à 94 % dans les données).

On cherche donc la SCALE qui minimise l'écart quadratique entre sigmoïde(note / SCALE) et le
résultat, sur un échantillon de positions (comme le « K » du tuning de Texel).

    python3 calibrer_echelle.py donnees/donnees_*.txt
"""
import math
import random
import sys

MAX = 2_000_000          # échantillon (largement suffisant)
fichiers = sys.argv[1:]
if not fichiers:
    sys.exit(__doc__)

points = []
for nom in fichiers:
    with open(nom) as f:
        for ligne in f:
            p = ligne.rstrip("\n").split(" | ")
            if len(p) == 3:
                try:
                    points.append((int(p[1]), float(p[2])))
                except ValueError:
                    pass
random.seed(1)
if len(points) > MAX:
    points = random.sample(points, MAX)

def erreur(k):
    return sum((r - 1 / (1 + math.exp(-s / k))) ** 2 for s, r in points) / len(points)

# Recherche par section dorée entre 50 et 1000
a, b = 50.0, 1000.0
g = (math.sqrt(5) - 1) / 2
c, d = b - g * (b - a), a + g * (b - a)
while b - a > 1:
    if erreur(c) < erreur(d):
        b, d = d, c
        c = b - g * (b - a)
    else:
        a, c = c, d
        d = a + g * (b - a)
k = round((a + b) / 2)
print(f"{len(points):,} positions".replace(",", " "))
print(f"SCALE optimale ≈ {k}   (erreur {erreur(k):.4f} ; avec 400 : {erreur(400):.4f})")
print("note   score attendu avec SCALE=%d   avec 400" % k)
for s in (50, 100, 200, 400, 800):
    print(f"{s:>4}   {1/(1+math.exp(-s/k)):>8.0%}                {1/(1+math.exp(-s/400)):>5.0%}")
