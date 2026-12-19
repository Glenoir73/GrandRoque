#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# build_wasm.sh — Compile le moteur d'échecs en WebAssembly pour la version web.
#
# Prérequis : Emscripten installé et activé dans le shell (emcc dans le PATH, via
# `source /chemin/vers/emsdk/emsdk_env.sh`).
#
# Utilisation (depuis n'importe quel dossier) :
#   bash web/build_wasm.sh
# Produit web/chess_engine.js et web/chess_engine.wasm, chargés par chess_worker.js.
# Après une recompilation, augmenter ENGINE_VERSION dans index.html (contourne le cache).
set -e
WEB="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
"$WEB/../nnue/reseau.sh"   # réseau intégré (téléchargé s'il manque)
ROOT="$WEB/.."

if ! command -v emcc >/dev/null 2>&1; then
    echo "ERREUR : emcc introuvable dans le PATH."
    echo "Active Emscripten d'abord : source /chemin/vers/emsdk/emsdk_env.sh"
    exit 1
fi

emcc -O3 -std=c++17 -DNDEBUG \
  "$ROOT"/core/engine/bitboard.cpp "$ROOT"/core/engine/magic.cpp "$ROOT"/core/engine/board.cpp \
  "$ROOT"/core/engine/movegen.cpp "$ROOT"/core/engine/zobrist.cpp "$ROOT"/core/engine/eval.cpp \
  "$ROOT"/core/engine/search.cpp "$ROOT"/core/engine/book.cpp "$ROOT"/core/engine/nnue.cpp \
  "$ROOT"/core/game/game.cpp "$ROOT"/core/game/langue.cpp \
  "$WEB"/wasm/WasmApi.cpp \
  -o "$WEB"/chess_engine.js \
  -s WASM=1 \
  -s EXPORTED_FUNCTIONS='["_echecs_init","_echecs_new_game","_echecs_search","_malloc","_free"]' \
  -s EXPORTED_RUNTIME_METHODS='["cwrap","UTF8ToString"]' \
  -s ALLOW_MEMORY_GROWTH=1 \
  -s INITIAL_MEMORY=67108864 \
  -s MODULARIZE=1 \
  -s EXPORT_NAME='ChessEngineModule' \
  -s ENVIRONMENT='worker' \
  -s FILESYSTEM=0

echo "Compilation terminée : $WEB/chess_engine.js + chess_engine.wasm"
