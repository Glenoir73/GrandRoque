#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# verifier_menaces.sh - Contrôles de l'essai « menaces » (20 décembre 2026) avant l'entraînement.
#
#   ./verifier_menaces.sh [fichier .data]
#
# 1. Compile nnue/valider_menaces (évaluation des réseaux 1536x8k8m, ignoré par git).
# 2. Compare, sur 2000 positions, les entrées actives calculées par l'entraînement (Rust,
#    rayons parcourus case par case) et par valider_menaces (C++, tables magiques du moteur) :
#    elles doivent être identiques.
# 3. Avec un fichier .data (carte graphique nécessaire) : mini-entraînement 768x8k8m, puis
#    comparaison de la sortie de bullet avec valider_menaces --fen (quelques centipions d'écart
#    au plus, l'arrondi de la quantification).
set -euo pipefail
ICI=$(cd "$(dirname "$0")" && pwd)
E="$ICI/../core/engine"
D="$ICI/../core/tests/donnees"
: "${HIP_PATH:=/usr}" "${GCN_ARCH_NAME:=gfx1151}" "${HSA_OVERRIDE_GFX_VERSION:=11.5.1}"
export HIP_PATH GCN_ARCH_NAME HSA_OVERRIDE_GFX_VERSION

g++ -std=c++17 -O3 -march=native -pthread -o "$ICI/valider_menaces" "$ICI/valider_menaces.cpp" \
    "$E/bitboard.cpp" "$E/magic.cpp" "$E/board.cpp" "$E/movegen.cpp" "$E/zobrist.cpp" \
    "$E/eval.cpp" "$E/search.cpp" "$E/book.cpp" "$E/nnue.cpp"
( cd "$ICI/entrainement" && cargo build -r ${CARGO_FEATURES:---features rocm} -q --bin entrees --bin entrainement )

T=$(mktemp -d)
"$ICI/entrainement/target/release/entrees" k8m < "$D/entrees_positions.txt" > "$T/rust.txt"
"$ICI/valider_menaces" --entrees "$D/entrees_positions.txt" > "$T/cpp.txt"
if cmp -s "$T/rust.txt" "$T/cpp.txt"; then
    echo "Entrées : identiques sur $(wc -l < "$T/rust.txt") positions."
else
    echo "Entrées : ÉCART entre l'entraînement et valider_menaces (première différence) :"
    diff "$T/rust.txt" "$T/cpp.txt" | head -4
    exit 1
fi

[ $# -ge 1 ] || { echo "(sans fichier .data : pas de mini-entraînement)"; rm -rf "$T"; exit 0; }
DONNEES=$(realpath "$1")
FENS=(
  "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 0 1"
  "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1"
  "r1b2rk1/pp3ppp/2n5/8/3N4/8/PP3PPP/R1B2RK1 w - - 0 1"
  "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1"
  "8/8/4k3/8/3PK3/8/8/8 w - - 0 1"
  "r1b2rk1/pp3ppp/2n5/8/3N4/8/PP3PPP/R1B2RK1 b - - 0 1"
)
LISTE=$(IFS=';'; echo "${FENS[*]}")
( cd "$T" && ECHECS_VERIF_LOTS=10 ECHECS_VERIF_FEN="$LISTE" \
    "$ICI/entrainement/target/release/entrainement" "$DONNEES" 1 154 0.2 verif-m 1 768x8k8m > verif.log 2>&1 ) \
    || { echo "mini-entraînement impossible, voir $T/verif.log"; exit 1; }
mapfile -t BULLET < <(grep -a '^VERIF ' "$T/verif.log" | sed 's/.* | //')
mapfile -t CPP < <(printf '%s\n' "${FENS[@]}" | "$ICI/valider_menaces" --fen "$T/checkpoints/verif-m-1/quantised.bin" 154)
echec=0
printf "   %10s %10s %8s\n" "bullet" "C++" "écart"
for i in "${!FENS[@]}"; do
    b=${BULLET[$i]:-?}; m=${CPP[$i]:-?}
    [[ "${FENS[$i]}" == *" b "* ]] && m=$(( -m ))   # bullet : point de vue du camp au trait
    printf "   %10s %10s %8s\n" "$b" "$m" "$(python3 -c "print(round(abs($b - ($m)), 1))")"
    python3 -c "import sys; sys.exit(0 if abs($b - ($m)) <= 5 + 0.03 * abs($b) else 1)" || echec=1
done
rm -rf "$T"
if [ $echec -eq 0 ]; then echo "OK : valider_menaces évalue les réseaux à menaces comme bullet."
else echo "ÉCART : envoyer cette sortie pour diagnostic."; exit 1; fi
