#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""
integrer_reseau.py - Intègre un réseau linéaire (quantised.bin de bullet) dans le moteur : écrit
core/engine/nnue_reseau.inc, compilé dans toutes les applications (Windows, Linux, Android, web,
adaptateur UCI). Aucun fichier à distribuer à côté des exécutables.

    python3 nnue/integrer_reseau.py nnue/reseaux/echecs1536x8k8-lin1536c.bin 154

Puis recompiler les applications (et web/build_wasm.sh pour la version web).
"""
import os
import sys

racine = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
args = sys.argv[1:]
if len(args) != 2:
    sys.exit(__doc__)
chemin, echelle = args[0], int(args[1])
donnees = open(chemin, "rb").read()
# Architectures reconnues par le moteur (core/engine/nnue.cpp) : réseaux linéaires, neurones par
# camp × seaux de sortie × seaux de roi
architectures = {f"{hl}" + ("x8" if s == 8 else "") + (f"k{r}" if r > 1 else ""):
                 2 * (r * 768 * hl + hl + s * 2 * hl + s)
                 for hl in (256, 512, 768, 1024, 1536, 2048) for s in (1, 8) for r in (1, 4, 8)}
tailles = sorted(architectures.values())
assert all(b - a >= 64 for a, b in zip(tailles, tailles[1:])), "deux architectures de tailles trop proches"
archi = next((a for a, t in architectures.items() if t <= len(donnees) < t + 64), None)
if archi is None:
    sys.exit(f"taille inattendue : {len(donnees)} octets (attendu : "
             + ", ".join(f"{t} pour {a}" for a, t in architectures.items()) + ", + bourrage)")

sortie = os.path.join(racine, "core", "engine", "nnue_reseau.inc")
with open(sortie, "w") as f:
    f.write(f"// Réseau NNUE intégré : {os.path.basename(chemin)}, architecture {archi}, échelle {echelle}.\n")
    f.write("// Fichier généré par nnue/integrer_reseau.py : ne pas modifier à la main.\n")
    f.write(f"constexpr int NNUE_ECHELLE_INTEGREE = {echelle};\n")
    f.write(f'constexpr const char* NNUE_NOM_INTEGRE = "{os.path.basename(chemin)}";\n')
    f.write("alignas(64) static const unsigned char NNUE_RESEAU_INTEGRE[] = {\n")
    for i in range(0, len(donnees), 24):
        f.write("".join(f"{b},".rjust(4) for b in donnees[i:i + 24]) + "\n")
    f.write("};\n")
print(f"{sortie} : {len(donnees)} octets, architecture {archi}, échelle {echelle}")
