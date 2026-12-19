#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""
extraire_ouvertures.py - Fabrique un livre d'ouvertures (EPD) pour les matchs de réglage, à partir
des positions générées par gen_donnees.py.

On garde les positions du tout début des parties (avant le 7e coup), donc juste après les
8-9 demi-coups aléatoires, et seulement si Stockfish les juge équilibrées (|note| <= 80) :
des ouvertures variées et jouables des deux côtés, sans rien télécharger.

    python3 extraire_ouvertures.py donnees/donnees_*.txt > ouvertures.epd
"""
import random
import sys

vues = set()
for nom in sys.argv[1:]:
    with open(nom) as f:
        for ligne in f:
            p = ligne.split(" | ")
            if len(p) != 3:
                continue
            champs = p[0].split()
            if len(champs) != 6 or int(champs[5]) > 6:
                continue
            try:
                if abs(int(p[1])) > 80:
                    continue
            except ValueError:
                continue
            vues.add(" ".join(champs[:4]))     # EPD : sans les compteurs de coups
lignes = list(vues)
random.seed(1)
random.shuffle(lignes)
for l in lignes[:20000]:
    print(l)
print(f"{min(len(lignes), 20000)} ouvertures", file=sys.stderr)
