#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# courbe.sh - Erreur d'entraînement de bullet passe par passe, lue dans le journal.
#
#   ./courbe.sh                 # lin2048.out, toutes les passes
#   ./courbe.sh lin2048.out 10  # une passe sur 10
#   ./courbe.sh lin2048.out 1 suivre   # en direct (Ctrl-C pour quitter)
# Colonnes : passe (superbatch), erreur moyenne de la passe (sur les données d'entraînement ;
# pour l'erreur sur des positions jamais vues, voir valider.sh).
cd "$(dirname "$0")"
JOURNAL=${1:-lin2048.out}
PAS=${2:-1}
filtre() { stdbuf -oL tr '\r' '\n' | sed -u 's/\x1b\[[0-9;]*m//g' \
    | grep --line-buffered -o "superbatch [0-9]* | time.*running loss [0-9.]*" \
    | awk -v pas="$PAS" '$2 % pas == 0 {print $2, $NF; fflush()}'; }
if [ "${3:-}" = suivre ]; then tail -f "$JOURNAL" | filtre
else filtre < "$JOURNAL"; fi
