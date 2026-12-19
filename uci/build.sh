#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Compile l'adaptateur UCI (moteur GrandRoque). Un seul binaire, aucune dependance externe.
#
#   uci/build.sh [chemin/de/sortie]
#   ARCH=x86-64-v3 uci/build.sh   # processeur cible : native (défaut), x86-64-v3 (AVX2),
#                                 # x86-64-v2 (SSE4.2), x86-64 (générique)
#
# Sans argument, le binaire sort dans uci/echecs-uci. -O3 et le jeu d'instructions du processeur
# accélèrent nettement le réseau (≈ +20 % de nœuds/s avec AVX2 par rapport à l'ancien -O2 générique),
# sans changer la recherche : à profondeur égale, mêmes coups et mêmes nœuds.
#
#   PGO=1 uci/build.sh            # avec compilation guidée par profil (deux fois plus long)
#
# Option PGO=1 : compilation guidée par profil : un binaire instrumenté joue le bench, puis le
# compilateur réorganise le code d'après les chemins réellement suivis (≈ +5-10 % de nœuds/s).
# Rien de propre au processeur : seulement l'ordre et l'intégration des fonctions. Mêmes coups,
# mêmes nœuds.
set -e
cd "$(dirname "$0")"
../nnue/reseau.sh   # réseau intégré (téléchargé s'il manque)
SORTIE="${1:-echecs-uci}"
ARCH="${ARCH:-native}"
PGO="${PGO:-0}"
SOURCES=(main.cpp
    ../core/game/game.cpp ../core/game/langue.cpp \
    ../core/engine/bitboard.cpp ../core/engine/magic.cpp ../core/engine/board.cpp \
    ../core/engine/movegen.cpp ../core/engine/zobrist.cpp ../core/engine/eval.cpp \
    ../core/engine/search.cpp ../core/engine/book.cpp ../core/engine/nnue.cpp \
    ../core/engine/syzygy.cpp ../core/engine/fathom/fathom.cpp)
OPTIONS=(-std=c++17 -O3 -march="$ARCH" -flto=auto -pthread -DGRANDROQUE_SYZYGY -I../core/engine/fathom)
if [ "$PGO" = "1" ]; then
    PROFIL="$(mktemp -d)"
    trap 'rm -rf "$PROFIL"' EXIT
    echo "PGO 1/3 : binaire instrumenté"
    g++ "${OPTIONS[@]}" -fprofile-generate -fprofile-update=atomic -fprofile-dir="$PROFIL" -o "$PROFIL/instrumente" "${SOURCES[@]}"
    echo "PGO 2/3 : bench"
    printf 'bench 12\nquit\n' | "$PROFIL/instrumente" > /dev/null
    echo "PGO 3/3 : binaire final"
    g++ "${OPTIONS[@]}" -fprofile-use -fprofile-correction -fprofile-dir="$PROFIL" -Wno-missing-profile -o "$SORTIE" "${SOURCES[@]}"
else
    g++ "${OPTIONS[@]}" -o "$SORTIE" "${SOURCES[@]}"
fi
echo "compile ($ARCH) : $(cd "$(dirname "$SORTIE")" && pwd)/$(basename "$SORTIE")"
