#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Valide le pont du JEU EN LIGNE sans Android : un vrai api.php, un vrai bot en face, et
# jni_online.cpp au milieu — le même fichier que compilera le NDK.
#
# Ce que cela attrape, et qu'un APK sur téléphone ne montrerait qu'après un déploiement :
# signatures JNI, appel retour vers le transport Java, références locales, cohérence des
# positions de l'instantané, et la traversée complète du protocole.
#
# Prérequis : un JDK, g++ et php.
set -e
cd "$(dirname "$0")"

command -v php >/dev/null || { echo "php est requis"; exit 1; }

if [ -z "$JAVA_HOME" ]; then
    JAVA_HOME=$(dirname "$(dirname "$(readlink -f "$(command -v javac)")")")
fi
echo "JDK : $JAVA_HOME"

PORT="${PORT:-8101}"
PSEUDO_BOT="BotTest"
TRAVAIL="$(mktemp -d)"

nettoyer() {
    [ -n "${PID_BOT:-}" ] && kill "$PID_BOT" 2>/dev/null || true
    [ -n "${PID_PHP:-}" ] && kill "$PID_PHP" 2>/dev/null || true
    wait 2>/dev/null || true
    rm -rf "$TRAVAIL"
}
trap nettoyer EXIT

# Base vierge : les sessions d'un essai précédent fausseraient les attentes.
cp ../../web/api.php "$TRAVAIL/"
php -S "127.0.0.1:$PORT" -t "$TRAVAIL" >"$TRAVAIL/php.log" 2>&1 &
PID_PHP=$!
sleep 1
URL="http://127.0.0.1:$PORT/api.php"

echo "=== Compilation de la bibliothèque native ==="
g++ -std=c++17 -O2 -shared -fPIC -pthread \
    -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/linux" \
    -o "$TRAVAIL/libechecs.so" \
    ../app/src/main/cpp/jni_bridge.cpp ../app/src/main/cpp/jni_online.cpp \
    ../../core/game/game.cpp ../../core/game/langue.cpp \
    ../../core/net/online.cpp ../../core/net/json.cpp \
    ../../core/engine/bitboard.cpp ../../core/engine/magic.cpp ../../core/engine/board.cpp \
    ../../core/engine/movegen.cpp ../../core/engine/zobrist.cpp ../../core/engine/eval.cpp \
    ../../core/engine/search.cpp ../../core/engine/book.cpp ../../core/engine/nnue.cpp

javac -d "$TRAVAIL" \
    org/quidam/echecs/OnlineEngine.java org/quidam/echecs/OnlineTransport.java \
    PontEnLigneTest.java

echo
echo "=== Lancement du bot adverse ==="
bash ../../bot/build.sh "$TRAVAIL/echecs-bot" >/dev/null
"$TRAVAIL/echecs-bot" --url "$URL" --pseudo "$PSEUDO_BOT" --niveau debutant \
    --reflexion-min 0 --sondage-lobby 1000 >"$TRAVAIL/bot.log" 2>&1 &
PID_BOT=$!
sleep 2
kill -0 "$PID_BOT" 2>/dev/null || { echo "le bot ne démarre pas :"; cat "$TRAVAIL/bot.log"; exit 1; }

echo
echo "=== Partie à travers le pont ==="
set +e
java -cp "$TRAVAIL" -Djava.library.path="$TRAVAIL" -Dfile.encoding=UTF-8 \
     PontEnLigneTest "$URL" "$PSEUDO_BOT"
CODE=$?
set -e

echo
echo "=== Journal du bot ==="
cat "$TRAVAIL/bot.log"

exit $CODE
