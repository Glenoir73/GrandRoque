#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Compile le moteur UCI pour ARM 64 bits (Android, Raspberry Pi, autres Linux arm64), en binaire
# statique : aucune bibliothèque requise sur la machine cible. Sur Android, il s'utilise avec les
# applications qui acceptent des moteurs UCI externes (DroidFish, Chess for Android...).
#
#   uci/build_arm64.sh [chemin/de/sortie]
#
# Compilateur : zig (pip install ziglang), qui contient tout ce qu'il faut pour cibler
# aarch64-linux-musl depuis un PC x86-64 ; pas besoin du NDK Android. Les boucles du réseau sont
# vectorisées en NEON par le compilateur (NEON fait partie de tout processeur ARMv8). Mêmes coups
# et même bench que sur x86. Vérification sans téléphone : qemu-aarch64-static (paquet
# qemu-user-static) lance le binaire sur le PC.
set -e
cd "$(dirname "$0")"
../nnue/reseau.sh
SORTIE="${1:-echecs-uci-arm64}"
if python3 -m ziglang version > /dev/null 2>&1; then ZIG=(python3 -m ziglang)
elif command -v zig > /dev/null; then ZIG=(zig)
else echo "zig introuvable : pip install ziglang (ou --break-system-packages)" >&2; exit 1; fi
SOURCES=(main.cpp
    ../core/game/game.cpp ../core/game/langue.cpp \
    ../core/engine/bitboard.cpp ../core/engine/magic.cpp ../core/engine/board.cpp \
    ../core/engine/movegen.cpp ../core/engine/zobrist.cpp ../core/engine/eval.cpp \
    ../core/engine/search.cpp ../core/engine/book.cpp ../core/engine/nnue.cpp \
    ../core/engine/syzygy.cpp ../core/engine/fathom/fathom.cpp)
# ARMv8.2 (Cortex-A55/A75 et suivants, la quasi-totalité des téléphones depuis 2018) : instructions
# de produit scalaire et calcul 16 bits ; CPU=generic pour les plus anciens.
CPU="${CPU:-cortex_a55}"
"${ZIG[@]}" c++ -target aarch64-linux-musl -mcpu="$CPU" -std=c++17 -O3 -static -s \
    -DGRANDROQUE_SYZYGY -I../core/engine/fathom -o "$SORTIE" "${SOURCES[@]}"
echo "compile (aarch64, $CPU) : $(cd "$(dirname "$SORTIE")" && pwd)/$(basename "$SORTIE")"
if command -v qemu-aarch64-static > /dev/null; then
    printf 'bench 13\nquit\n' | qemu-aarch64-static "$SORTIE" | grep "Nodes searched"
fi
