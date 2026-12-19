#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Valide le pont JNI SANS Android : compile jni_bridge.cpp avec le JDK de la machine, puis
# joue une partie complete a travers lui.
#
# Pourquoi c'est utile : la correction du pont (signatures, encodage UTF-8, concurrence,
# references locales JNI) se verifie ici en quelques secondes, alors qu'il faudrait sinon
# construire un APK et le deployer sur un telephone pour constater une erreur.
#
# Prerequis : un JDK (variable JAVA_HOME, ou un javac dans le PATH) et g++.
set -e
cd "$(dirname "$0")"

if [ -z "$JAVA_HOME" ]; then
    JAVA_HOME=$(dirname "$(dirname "$(readlink -f "$(command -v javac)")")")
fi
echo "JDK : $JAVA_HOME"

OUT="${TMPDIR:-/tmp}/echecs_jnitest"
mkdir -p "$OUT"

g++ -std=c++17 -O2 -shared -fPIC -pthread \
    -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/linux" \
    -o "$OUT/libechecs.so" \
    ../app/src/main/cpp/jni_bridge.cpp \
    ../../core/game/game.cpp ../../core/game/langue.cpp \
    ../../core/engine/bitboard.cpp ../../core/engine/magic.cpp ../../core/engine/board.cpp \
    ../../core/engine/movegen.cpp ../../core/engine/zobrist.cpp ../../core/engine/eval.cpp \
    ../../core/engine/search.cpp ../../core/engine/book.cpp ../../core/engine/nnue.cpp

javac -d "$OUT" org/quidam/echecs/ChessEngine.java PontTest.java
java -cp "$OUT" -Djava.library.path="$OUT" -Dfile.encoding=UTF-8 PontTest
