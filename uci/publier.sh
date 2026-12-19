#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# publier.sh - Prépare une version publique de GrandRoque (pour les testeurs du CCRL, etc.) :
#   dist/GrandRoque-<version>/
#       GrandRoque-<version>-linux-avx2      Linux x86-64, processeurs récents (AVX2, ≈ 2015 et après)
#       GrandRoque-<version>-linux-sse42     Linux x86-64, processeurs plus anciens (SSE4.2 + POPCNT)
#       GrandRoque-<version>-avx2.exe        Windows x64 (MinGW-w64, statique, sans DLL)
#       GrandRoque-<version>-sse42.exe
#       README.txt                           notes de version (anglais, pour les testeurs)
#       FATHOM-LICENSE.txt                   notice MIT de Fathom, obligatoire (compilé dans les binaires)
#   dist/GrandRoque-<version>.zip
# Licence : graticiel (exécutables gratuits, code non publié), voir LISEZMOI_PUBLICATION.txt.
# Exécutables statiques, réseau intégré : un seul fichier à copier. Version : VERSION de main.cpp.
# Chaque exécutable Linux joue le bench, qui doit donner le même nombre de nœuds que uci/build.sh
# (affiché à la fin) : sinon, ne pas publier.
#
#   sudo apt install g++-mingw-w64-x86-64-posix     # une fois, pour Windows
#   uci/publier.sh
set -euo pipefail
cd "$(dirname "$0")"
../nnue/reseau.sh   # réseau intégré (téléchargé s'il manque)
VERSION=$(grep -oP 'VERSION = "\K[^"]+' main.cpp)
NOM="GrandRoque-$VERSION"
DIST="../dist/$NOM"
rm -rf "$DIST" "../dist/$NOM.zip"
mkdir -p "$DIST"
SOURCES=(main.cpp ../core/game/game.cpp ../core/game/langue.cpp ../core/engine/bitboard.cpp
    ../core/engine/magic.cpp ../core/engine/board.cpp ../core/engine/movegen.cpp
    ../core/engine/zobrist.cpp ../core/engine/eval.cpp ../core/engine/search.cpp
    ../core/engine/book.cpp ../core/engine/nnue.cpp
    ../core/engine/syzygy.cpp ../core/engine/fathom/fathom.cpp)
# Linux : PGO comme build.sh (bench de l'exécutable instrumenté, puis recompilation avec le profil)
for cible in "avx2:x86-64-v3" "sse42:x86-64-v2"; do
    sortie="$DIST/$NOM-linux-${cible%%:*}"
    OPTIONS=(-std=c++17 -O3 -march="${cible#*:}" -flto=auto -pthread -DGRANDROQUE_SYZYGY
             -I../core/engine/fathom -static)
    PROFIL=$(mktemp -d /tmp/pgo-linux.XXXXXX)
    g++ "${OPTIONS[@]}" -fprofile-generate -fprofile-update=atomic -fprofile-dir="$PROFIL" \
        -o "$PROFIL/instrumente" "${SOURCES[@]}"
    "$PROFIL/instrumente" bench > /dev/null 2>&1
    g++ "${OPTIONS[@]}" -fprofile-use -fprofile-correction -fprofile-dir="$PROFIL" -Wno-missing-profile \
        -s -o "$sortie" "${SOURCES[@]}"
    rm -rf "$PROFIL"
    echo "compilé : $sortie ($("$sortie" bench 2>&1 | awk '/Nodes searched/{print $4}') nœuds au bench)"
done
BENCH=$("$DIST/$NOM-linux-avx2" bench 2>&1 | awk '/Nodes searched/{print $4}')
if command -v x86_64-w64-mingw32-g++-posix >/dev/null; then
    ./build_windows.sh "$DIST"
else
    echo "MinGW absent : pas d'exécutables Windows (sudo apt install g++-mingw-w64-x86-64-posix)"
fi
cp ../core/engine/fathom/LICENSE "$DIST/FATHOM-LICENSE.txt"
cp ../LICENSE "$DIST/LICENSE.txt"
RESEAU=$(grep -oP 'NNUE_NOM_INTEGRE = "\K[^"]+' ../core/engine/nnue_reseau.inc || echo "?")
sed -e "/^(Gabarit/d" -e "s/@VERSION@/$VERSION/g" -e "s/@RESEAU@/$RESEAU/g" -e "s/@BENCH@/$BENCH/g" \
    LISEZMOI_PUBLICATION.txt > "$DIST/README.txt"
( cd ../dist && zip -qr "$NOM.zip" "$NOM" )
echo "prêt : dist/$NOM.zip"
ls -la "$DIST"
