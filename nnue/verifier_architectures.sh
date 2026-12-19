#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# verifier_architectures.sh - Vérifie, pour chaque architecture, que le moteur lit le réseau
# produit par bullet exactement comme bullet l'évalue.
#
#   ./verifier_architectures.sh <fichier .data> [architectures…]
#   ./verifier_architectures.sh donnees/melange.data              # toutes les architectures
#   ./verifier_architectures.sh donnees/melange.data 1536x8k8 2048x8k8
#
# À lancer une fois sur le serveur (carte graphique nécessaire : bullet n'entraîne pas sur le
# processeur), avant les vrais entraînements. Pour chaque architecture : un mini-entraînement
# (10 lots de 1024 positions, quelques secondes), puis comparaison, sur 6 positions de 32 à 5
# pièces (donc tous les seaux de sortie), de la sortie de bullet (réseau en virgule flottante)
# avec l'évaluation du moteur (réseau quantifié). Les écarts doivent rester de l'ordre de
# quelques centipions (arrondi de la quantification) ; un écart de dizaines ou de centaines de
# centipions, ou de signe, signale une erreur de format.
set -euo pipefail
ICI=$(cd "$(dirname "$0")" && pwd)
DONNEES=$(realpath "${1:?fichier .data}")
shift
ARCHIS=("$@")
[ ${#ARCHIS[@]} -gt 0 ] || ARCHIS=(256 256x8 512x8 768x8k4 1024x8k8 1536x8k8 2048x8k8)
: "${HIP_PATH:=/usr}" "${GCN_ARCH_NAME:=gfx1151}" "${HSA_OVERRIDE_GFX_VERSION:=11.5.1}"
export HIP_PATH GCN_ARCH_NAME HSA_OVERRIDE_GFX_VERSION

# Positions de 32, 32, 22, 13, 5 pièces, et une avec les Noirs au trait
FENS=(
  "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 0 1"
  "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1"
  "r1b2rk1/pp3ppp/2n5/8/3N4/8/PP3PPP/R1B2RK1 w - - 0 1"
  "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1"
  "8/8/4k3/8/3PK3/8/8/8 w - - 0 1"
  "r1b2rk1/pp3ppp/2n5/8/3N4/8/PP3PPP/R1B2RK1 b - - 0 1"
)
LISTE=$(IFS=';'; echo "${FENS[*]}")

# Évaluation du moteur : test_nnue --fen (point de vue des Blancs)
E="$ICI/../core/engine"
EVAL=$(mktemp -d)/test_nnue
g++ -std=c++17 -O2 -o "$EVAL" "$ICI/../core/tests/test_nnue.cpp" \
    "$E/bitboard.cpp" "$E/magic.cpp" "$E/board.cpp" "$E/movegen.cpp" "$E/zobrist.cpp" \
    "$E/eval.cpp" "$E/search.cpp" "$E/book.cpp" "$E/nnue.cpp"

TRAVAIL=$(mktemp -d)
echec=0
( cd "$ICI/entrainement" && cargo build -r --features rocm -q )

# Compare la sortie de bullet (journal $1) et l'évaluation du moteur (réseau $2) ; $3 : nom
# d'architecture, pour la tolérance.
comparer() {
    local journal=$1 reseau=$2 a=$3
    mapfile -t BULLET < <(grep -a '^VERIF ' "$journal" | sed 's/.* | //')
    mapfile -t MOTEUR < <(printf '%s\n' "${FENS[@]}" | "$EVAL" "$reseau" 154 --fen)
    printf "   %-8s %10s %10s %8s\n" "pièces" "bullet" "moteur" "écart"
    for i in "${!FENS[@]}"; do
        fen=${FENS[$i]}
        pieces=$(echo "${fen%% *}" | tr -cd 'pnbrqkPNBRQK' | wc -c)
        b=${BULLET[$i]:-?}
        m=${MOTEUR[$i]:-?}
        # bullet : point de vue du camp au trait ; moteur : point de vue des Blancs
        [[ "$fen" == *" b "* ]] && m=$(( -m ))
        ecart=$(python3 -c "print(round(abs($b - ($m)), 1))" 2>/dev/null || echo "?")
        printf "   %-8s %10s %10s %8s\n" "$pieces" "$b" "$m" "$ecart"
        tol="5 + 0.03 * abs($b)"
        python3 -c "import sys; sys.exit(0 if abs($b - ($m)) <= $tol else 1)" 2>/dev/null || echec=1
    done
}

for a in "${ARCHIS[@]}"; do
    echo "== architecture $a"
    ( cd "$TRAVAIL" && ECHECS_VERIF_LOTS=10 ECHECS_VERIF_FEN="$LISTE" \
        "$ICI/entrainement/target/release/entrainement" "$DONNEES" 1 154 0.2 "verif-$a" 1 "$a" \
        > "verif-$a.log" 2>&1 ) || { echo "   entraînement impossible, voir $TRAVAIL/verif-$a.log"; echec=1; continue; }
    comparer "$TRAVAIL/verif-$a.log" "$TRAVAIL/checkpoints/verif-$a-1/quantised.bin" "$a"
done
rm -rf "$TRAVAIL"
if [ $echec -eq 0 ]; then echo "OK : le moteur lit chaque architecture comme bullet l'évalue."
else echo "ÉCART : envoyer cette sortie pour diagnostic."; exit 1; fi
