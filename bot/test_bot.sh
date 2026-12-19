#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Valide le bot de bout en bout : un vrai api.php, un vrai bot, un vrai adversaire.
#
# Rien n'est simule ici. Le serveur PHP arbitre, le bot est le binaire qui sera installe en
# service, et test_humain joue le role du joueur en face. Si ce script passe, le bot accepte
# les defis, joue des coups legaux et revient au lobby a la fin de la partie.
set -e
cd "$(dirname "$0")"

PORT="${PORT:-8099}"
PSEUDO_BOT="BotTest"
TRAVAIL="$(mktemp -d)"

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
. "$(dirname "$0")/../core/tests/locale_fr.sh"

# Base vierge : les sessions et parties d'un essai precedent fausseraient les attentes.
cp ../web/api.php "$TRAVAIL/"
php -S "127.0.0.1:$PORT" -t "$TRAVAIL" >"$TRAVAIL/php.log" 2>&1 &
PID_PHP=$!
sleep 1

URL="http://127.0.0.1:$PORT/api.php"

echo "=== Compilation ==="
bash build.sh "$TRAVAIL/echecs-bot"
g++ -std=c++17 -O2 -pthread -o "$TRAVAIL/test_humain" \
    test_humain.cpp ../core/tests/http_sockets.cpp \
    ../core/net/online.cpp ../core/net/json.cpp \
    ../core/game/game.cpp ../core/game/langue.cpp \
    ../core/engine/bitboard.cpp ../core/engine/magic.cpp ../core/engine/board.cpp \
    ../core/engine/movegen.cpp ../core/engine/zobrist.cpp ../core/engine/eval.cpp \
    ../core/engine/search.cpp ../core/engine/book.cpp ../core/engine/nnue.cpp

echo
echo "=== Lancement du bot ==="
# Niveau Debutant et reflexion minimale nulle : on valide le comportement, pas la force.
# --hote force l'en-tete Host : c'est le chemin reellement utilise en production, ou le
# bot se connecte en boucle locale pour atteindre un vhost nomme.
"${PREFIXE_FR[@]}" "$TRAVAIL/echecs-bot" --url "$URL" --hote "tools.exemple.test" \
    --pseudo "$PSEUDO_BOT" --niveau debutant --reflexion-min 0 --sondage-lobby 1000 >"$TRAVAIL/bot.log" 2>&1 &
PID_BOT=$!
sleep 2

if ! kill -0 "$PID_BOT" 2>/dev/null; then
    echo "le bot s'est arrete immediatement :"
    cat "$TRAVAIL/bot.log"
    exit 1
fi

echo
echo "=== Partie ==="
set +e
"$TRAVAIL/test_humain" "$URL" "$PSEUDO_BOT"
CODE=$?
set -e

echo
echo "=== Journal du bot ==="
cat "$TRAVAIL/bot.log"

echo
echo "=== Arret propre (SIGTERM) ==="
kill -TERM "$PID_BOT"
for _ in $(seq 1 20); do kill -0 "$PID_BOT" 2>/dev/null || break; sleep 0.25; done
if kill -0 "$PID_BOT" 2>/dev/null; then
    echo " ECHEC le bot ignore SIGTERM"
    CODE=1
else
    wait "$PID_BOT" 2>/dev/null
    tail -2 "$TRAVAIL/bot.log"
    echo "  ok   le bot s'arrete sur SIGTERM"
fi
unset PID_BOT

exit $CODE
