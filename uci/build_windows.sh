#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Compile GrandRoque pour Windows x64 depuis Linux (MinGW-w64), pour une publication (CCRL…).
# Deux exécutables statiques, sans DLL, réseau intégré :
#   GrandRoque-<version>-avx2.exe    processeurs récents (AVX2, ≈ 2015 et après)
#   GrandRoque-<version>-sse42.exe   processeurs plus anciens (SSE4.2 + POPCNT)
#
# Avec Wine, optimisation guidée par profil (PGO, comme build.sh sous Linux) : un exécutable
# instrumenté est compilé, son bench tourne sous Wine (vitesse normale, pas d'émulation) et écrit
# le profil, puis l'exécutable final est recompilé avec. Le bench final est relancé sous Wine pour
# vérifier le nombre de nœuds. Sans Wine (ou PGO=0) : compilation simple, sans profil.
#
#   sudo apt install g++-mingw-w64-x86-64-posix wine wine64    # une fois
#   uci/build_windows.sh [dossier de sortie]                    # défaut : uci/windows/
set -e
cd "$(dirname "$0")"
../nnue/reseau.sh   # réseau intégré (téléchargé s'il manque)
VERSION=$(grep -oP 'VERSION = "\K[^"]+' main.cpp)
SORTIE="${1:-windows}"
mkdir -p "$SORTIE"
CXX=x86_64-w64-mingw32-g++-posix
command -v "$CXX" >/dev/null || { echo "$CXX absent : sudo apt install g++-mingw-w64-x86-64-posix"; exit 1; }
PGO=${PGO:-1}
if [ "$PGO" = 1 ] && ! command -v wine >/dev/null; then
    echo "Wine absent : compilation sans PGO (sudo apt install wine wine64)"
    PGO=0
fi
export WINEDEBUG=-all
# Pas de fenêtre d'installation de Mono ou Gecko au premier lancement de Wine (serveur sans écran)
export WINEDLLOVERRIDES="mscoree,mshtml="
SOURCES=(main.cpp ../core/game/game.cpp ../core/game/langue.cpp ../core/engine/bitboard.cpp
    ../core/engine/magic.cpp ../core/engine/board.cpp ../core/engine/movegen.cpp
    ../core/engine/zobrist.cpp ../core/engine/eval.cpp ../core/engine/search.cpp
    ../core/engine/book.cpp ../core/engine/nnue.cpp
    ../core/engine/syzygy.cpp ../core/engine/fathom/fathom.cpp)
noeuds() { wine "$1" bench 2>&1 | tr -d '\r' | awk '/Nodes searched/{print $4}'; }

for cible in "avx2:x86-64-v3" "sse42:x86-64-v2"; do
    nom="GrandRoque-$VERSION-${cible%%:*}.exe"
    OPTIONS=(-std=c++17 -O3 -march="${cible#*:}" -flto=auto -pthread -DGRANDROQUE_SYZYGY
             -I../core/engine/fathom -static)
    if [ "$PGO" = 1 ]; then
        PROFIL=$(mktemp -d /tmp/pgo-win.XXXXXX)
        echo "== $nom : compilation instrumentée"
        "$CXX" "${OPTIONS[@]}" -fprofile-generate -fprofile-update=atomic -fprofile-dir="$PROFIL" \
            -o "$PROFIL/instrumente.exe" "${SOURCES[@]}"
        echo "== $nom : bench instrumenté sous Wine"
        timeout 600 wine "$PROFIL/instrumente.exe" bench > /dev/null 2>&1 || true
        echo "== $nom : compilation avec le profil"
        if ! find "$PROFIL" -name '*.gcda' | grep -q .; then
            echo "aucun profil écrit sous Wine : $nom compilé sans PGO"
            "$CXX" "${OPTIONS[@]}" -s -o "$SORTIE/$nom" "${SOURCES[@]}"
        else
            "$CXX" "${OPTIONS[@]}" -fprofile-use -fprofile-correction -fprofile-dir="$PROFIL" \
                -Wno-missing-profile -s -o "$SORTIE/$nom" "${SOURCES[@]}"
        fi
        rm -rf "$PROFIL"
        echo "compilé : $SORTIE/$nom ($(noeuds "$SORTIE/$nom") nœuds au bench)"
    else
        "$CXX" "${OPTIONS[@]}" -s -o "$SORTIE/$nom" "${SOURCES[@]}"
        echo "compilé : $SORTIE/$nom"
    fi
done
