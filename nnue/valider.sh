#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# valider.sh - Erreur de validation de toutes les sauvegardes d'un entraînement.
#
#   ./valider.sh <validation.txt> <nom de l'entraînement> [échelle] [poids du résultat]
#
# Exemple, après « cargo run … m200 5 » (sauvegarde toutes les 5 superbatches) :
#   ./valider.sh validation/donnees_00.txt m200 154 0.2
#
# Affiche l'erreur de chaque sauvegarde entrainement/checkpoints/<nom>-<n>/quantised.bin, dans
# l'ordre. Tant qu'elle baisse, l'entraînement apprend encore ; quand elle remonte alors que
# l'erreur d'entraînement continue de baisser, le réseau apprend ses données par cœur.
set -euo pipefail
ICI=$(cd "$(dirname "$0")" && pwd)
VALIDATION=${1:?fichier de validation}
NOM=${2:?"nom de l'entraînement"}
ECHELLE=${3:-154}
POIDS=${4:-0.2}

PROG="$ICI/valider"
E="$ICI/../core/engine"
# Recompiler si le programme manque ou si une source a changé, y compris celles du moteur (une
# ancienne version ne connaît pas les architectures ajoutées depuis : réseau « illisible »).
A_JOUR=1
[ -x "$PROG" ] || A_JOUR=0
for f in "$ICI/valider.cpp" "$E"/*.cpp "$E"/*.h; do [ "$f" -nt "$PROG" ] && A_JOUR=0; done
if [ "$A_JOUR" = 0 ]; then
    g++ -std=c++17 -O2 -pthread -o "$PROG" "$ICI/valider.cpp" \
        "$E/bitboard.cpp" "$E/magic.cpp" "$E/board.cpp" "$E/movegen.cpp" "$E/zobrist.cpp" \
        "$E/eval.cpp" "$E/search.cpp" "$E/book.cpp" "$E/nnue.cpp"
fi

RESEAUX=()
for d in $(ls -d "$ICI/entrainement/checkpoints/$NOM"-*/ 2>/dev/null | sort -V); do
    RESEAUX+=("${d%/}/quantised.bin")
done
[ ${#RESEAUX[@]} -gt 0 ] || { echo "aucune sauvegarde entrainement/checkpoints/$NOM-*/"; exit 1; }
"$PROG" "$VALIDATION" "$ECHELLE" "$POIDS" "${RESEAUX[@]}"
