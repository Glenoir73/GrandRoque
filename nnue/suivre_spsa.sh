#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# suivre_spsa.sh [pas] [journal] - évolution de chaque paramètre du réglage SPSA (une colonne toutes
# les [pas] itérations, 50 par défaut). Journal : resultats_tests/spsa2.log s'il existe, sinon
# resultats_tests/spsa.log (ou celui donné en 2e argument, ou la variable JOURNAL).
# Paramètres de départ : spsa_parametres.txt, ou la variable PARAMS.
# « ← » : paramètre qui s'est déplacé d'au moins 5 % de sa valeur de départ.
cd "$(dirname "$0")"
J=${2:-${JOURNAL:-}}
if [ -z "$J" ]; then
    if [ -f resultats_tests/spsa2.log ]; then J=resultats_tests/spsa2.log; else J=resultats_tests/spsa.log; fi
fi
PAS=${1:-50} JOURNAL="$J" PARAMS="${PARAMS:-spsa_parametres.txt}" python3 - <<'FIN'
import re
import os; pas = int(os.environ["PAS"]); journal = os.environ["JOURNAL"]
depart = {l.split()[0]: float(l.split()[1]) for l in open(os.environ["PARAMS"])
          if l.split() and not l.startswith("#")}
lignes = [l for l in open(journal) if "|" in l]
if not lignes:
    raise SystemExit(f"{journal} : aucune itération pour l'instant")
k = [int(l.split("/")[0]) for l in lignes]
# Anciens noms (préfixe R2, jusqu'au 14 décembre 2026) traduits comme dans spsa.py
ANCIENS = {"R2Sans": "Desactiver", "R2Bonus": "HistBonus", "R2BonusMax": "HistBonusMax",
           "R2Malus": "HistMalus", "R2MalusMax": "HistMalusMax", "NnueAspiration": "Aspiration"}
def nom_actuel(n):
    return ANCIENS.get(n) or (n[2:] if n.startswith("R2") and n[2:3].isupper() else n)
depart = {nom_actuel(n): v for n, v in depart.items()}
val = [dict((nom_actuel(a), float(b)) for a, b in re.findall(r"(\w+)=([-\d.]+)", l.split("|")[1])) for l in lignes]
cols = [i for i in range(len(lignes)) if k[i] % pas == 0] + [len(lignes) - 1]
cols = sorted(set(cols))
print(f"{journal}")
print(f"{'paramètre':<15}{'départ':>8}" + "".join(f"{k[i]:>8}" for i in cols) + f"{'écart':>9}")
for n, d in depart.items():
    if n not in val[-1]:
        continue                      # paramètre absent de ce journal (réglage plus ancien)
    x = val[-1][n]
    print(f"{n:<15}{d:>8g}" + "".join(f"{val[i].get(n, float('nan')):>8.1f}" for i in cols) + f"{x - d:>+8.1f}{' ←' if abs(x - d) >= 0.05 * max(abs(d), 1) else ''}")
FIN
