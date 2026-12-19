#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Fait jouer le client en ligne contre un VRAI api.php, lance ici en local.
#
# Pourquoi c'est utile : le protocole se verifie contre le serveur qui l'implemente, et non
# contre l'idee qu'on s'en fait. Les erreurs de conversion de coordonnees, de reconstruction
# FEN ou de machine a etats se voient immediatement.
#
# Prerequis : php avec pdo_sqlite, et g++.
set -e
cd "$(dirname "$0")"

PORT=${PORT:-8111}
RACINE=$(mktemp -d)
cp ../../web/api.php "$RACINE/"

php -S "127.0.0.1:$PORT" -t "$RACINE" >/dev/null 2>&1 &
PHP_PID=$!
trap 'kill $PHP_PID 2>/dev/null; rm -rf "$RACINE"' EXIT

# Attendre que le serveur reponde
for _ in $(seq 1 40); do
    if php -r "exit(@file_get_contents('http://127.0.0.1:$PORT/api.php?action=x') === false ? 1 : 0);" 2>/dev/null; then
        break
    fi
    sleep 0.1
done

OUT="${TMPDIR:-/tmp}/test_online_echecs"
g++ -std=c++17 -O2 -pthread -o "$OUT" \
    test_online.cpp http_sockets.cpp \
    ../net/json.cpp ../net/online.cpp \
    ../game/game.cpp ../game/langue.cpp \
    ../engine/bitboard.cpp ../engine/magic.cpp ../engine/board.cpp ../engine/movegen.cpp \
    ../engine/zobrist.cpp ../engine/eval.cpp ../engine/search.cpp ../engine/book.cpp ../engine/nnue.cpp

"$OUT" "http://127.0.0.1:$PORT/api.php"
