#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Compile le client Windows (Echecs.exe : fenêtre Win32, Direct2D, DirectWrite) depuis Linux avec
# MinGW-w64, sans Visual Studio. Même code que le projet Echecs.vcxproj, mais compilé par GCC :
# le moteur intégré y est plus rapide qu'avec MSVC. Exécutable statique, sans DLL, icône et
# manifeste (styles visuels, mise à l'échelle par moniteur, UTF-8) intégrés.
#
#   sudo apt install g++-mingw-w64-x86-64-posix        # une fois
#   windows/build_mingw.sh [dossier de sortie]          # défaut : windows/build/
#   ARCH=x86-64-v2 windows/build_mingw.sh               # vieux PC sans AVX2 (plus lent)
set -e
cd "$(dirname "$0")"
../nnue/reseau.sh   # réseau intégré (téléchargé s'il manque)
SORTIE="${1:-build}"
mkdir -p "$SORTIE"
CXX=x86_64-w64-mingw32-g++-posix
RC=x86_64-w64-mingw32-windres
command -v "$CXX" >/dev/null || { echo "$CXX absent : sudo apt install g++-mingw-w64-x86-64-posix"; exit 1; }
ARCH=${ARCH:-x86-64-v3}
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

# Ressources : celles d'Echecs.rc (icône) + le manifeste, que Visual Studio ajoute de lui-même
cat > "$TMP/ressources.rc" <<EOF
#include "Echecs.rc"
1 24 "app.manifest"
EOF
"$RC" -I. "$TMP/ressources.rc" -O coff -o "$TMP/ressources.o"

"$CXX" -std=c++17 -O3 -march="$ARCH" -flto=auto -municode -mwindows -static -s \
    -DNOMINMAX -DWIN32_LEAN_AND_MEAN -DUNICODE -D_UNICODE -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 -DNDEBUG \
    -o "$SORTIE/Echecs.exe" \
    src/WinMain.cpp src/http_winhttp.cpp \
    ../desktop/ui/AppCore.cpp ../desktop/ui/Lang.cpp ../desktop/app/SettingsWin.cpp \
    ../core/net/reseau.cpp ../core/net/json.cpp ../core/net/online.cpp \
    ../core/game/game.cpp ../core/game/langue.cpp \
    ../core/engine/bitboard.cpp ../core/engine/magic.cpp ../core/engine/board.cpp \
    ../core/engine/movegen.cpp ../core/engine/zobrist.cpp ../core/engine/eval.cpp \
    ../core/engine/search.cpp ../core/engine/book.cpp ../core/engine/nnue.cpp \
    "$TMP/ressources.o" \
    -ld2d1 -ldwrite -ldwmapi -lwinhttp -lwinmm -lole32
echo "compilé : $SORTIE/Echecs.exe ($ARCH)"
