#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Compile le bot nativement. Rien d'autre que g++ et la bibliotheque standard : pas de TLS,
# donc pas de libcurl ni d'OpenSSL — le bot s'adresse a api.php en clair, sur la machine meme.
set -e
cd "$(dirname "$0")"
../nnue/reseau.sh   # réseau intégré (téléchargé s'il manque)

SORTIE="${1:-echecs-bot}"
# Processeur cible : celui de la machine qui compile (AVX2 si elle l'a : réseau bien plus rapide).
# ARCH=x86-64-v2 bash build.sh pour un binaire à copier sur une autre machine plus ancienne.
ARCH="${ARCH:-native}"

g++ -std=c++17 -O3 -march="$ARCH" -pthread -o "$SORTIE" \
    main.cpp http_bot.cpp \
    ../core/net/online.cpp ../core/net/json.cpp \
    ../core/game/game.cpp ../core/game/langue.cpp \
    ../core/engine/bitboard.cpp ../core/engine/magic.cpp ../core/engine/board.cpp \
    ../core/engine/movegen.cpp ../core/engine/zobrist.cpp ../core/engine/eval.cpp \
    ../core/engine/search.cpp ../core/engine/book.cpp ../core/engine/nnue.cpp

echo "compilé : $(realpath "$SORTIE")"
