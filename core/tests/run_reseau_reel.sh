#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Le FIL RESEAU contre un vrai api.php et un vrai bot.
#
# Comble le trou entre run_online.sh (qui exerce le protocole en pilotant online::Client pas a
# pas) et test_reseau.cpp (qui exerce le fil avec un transport factice). Ici le fil est branche
# sur le vrai serveur, et le test ne regarde que l'INSTANTANE — exactement ce que l'interface
# affiche. C'est ce chemin-la qui laissait un defi sans suite.
set -e
cd "$(dirname "$0")"

PORT=${PORT:-8123}
TRAVAIL=$(mktemp -d)
cp ../../web/api.php "$TRAVAIL/"

nettoyer() {
    [ -n "${PID_BOT:-}" ] && kill "$PID_BOT" 2>/dev/null || true
    [ -n "${PID_PHP:-}" ] && kill "$PID_PHP" 2>/dev/null || true
    wait 2>/dev/null || true
    rm -rf "$TRAVAIL"
}
trap nettoyer EXIT

command -v php >/dev/null || { echo "php est requis"; exit 1; }

# Sous une locale a VIRGULE DECIMALE. Ce n'est pas du zele : le defaut qui bloquait le client
# Qt apres un defi accepte venait de la — strtod suivait LC_NUMERIC et avalait la virgule
# apres « "game_id":62 » — et il ne se voyait QUE dans cette condition. Le banc d'essai tourne
# donc dans le cas difficile, et genere la locale si la machine ne l'a pas.
. "$(dirname "$0")/locale_fr.sh"

php -S "127.0.0.1:$PORT" -t "$TRAVAIL" >"$TRAVAIL/php.log" 2>&1 &
PID_PHP=$!
sleep 1
URL="http://127.0.0.1:$PORT/api.php"

echo "=== Compilation ==="
bash ../../bot/build.sh "$TRAVAIL/echecs-bot"

OUT="$TRAVAIL/test_reseau_reel"
g++ -std=c++17 -O2 -pthread -o "$OUT" \
    test_reseau_reel.cpp http_sockets.cpp \
    ../net/reseau.cpp ../net/online.cpp ../net/json.cpp \
    ../game/game.cpp ../game/langue.cpp \
    ../engine/bitboard.cpp ../engine/magic.cpp ../engine/board.cpp ../engine/movegen.cpp \
    ../engine/zobrist.cpp ../engine/eval.cpp ../engine/search.cpp ../engine/book.cpp ../engine/nnue.cpp

echo "=== Lancement du bot ==="
"${PREFIXE_FR[@]}" "$TRAVAIL/echecs-bot" --url "$URL" --pseudo "Ordinateur facile" --niveau debutant \
    --reflexion-min 0 --sondage-lobby 1000 >"$TRAVAIL/bot.log" 2>&1 &
PID_BOT=$!
sleep 2
kill -0 "$PID_BOT" 2>/dev/null || { echo "le bot s'est arrete :"; cat "$TRAVAIL/bot.log"; exit 1; }

set +e
"${PREFIXE_FR[@]}" "$OUT" "$URL"
CODE=$?
set -e
if [ $CODE -ne 0 ]; then
    echo
    echo "=== Journal du bot ==="
    tail -25 "$TRAVAIL/bot.log"
fi
exit $CODE
