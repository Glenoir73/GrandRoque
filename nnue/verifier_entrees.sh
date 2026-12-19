#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# verifier_entrees.sh - Régénère la référence des entrées actives calculées par bullet et la
# compare au moteur. À relancer si la disposition des seaux de roi (DISPOSITION_ROI4/8, dans
# nnue/entrainement/src/lib.rs ET core/engine/nnue.cpp) ou la version de bullet change.
#
#   ./verifier_entrees.sh            (sans carte graphique : compile bullet sans rocm)
#
# Écrit core/tests/donnees/entrees_bullet_{768,k4,k8}.txt, contrôlés ensuite par core/tests/run.sh.
set -euo pipefail
ICI=$(cd "$(dirname "$0")" && pwd)
D="$ICI/../core/tests/donnees"
( cd "$ICI/entrainement" && cargo build -r ${CARGO_FEATURES:-} --bin entrees -q )
for m in 768 k4 k8; do
    "$ICI/entrainement/target/release/entrees" $m < "$D/entrees_positions.txt" > "$D/entrees_bullet_$m.txt"
done
E="$ICI/../core/engine"
g++ -std=c++17 -O2 -o /tmp/test_entrees "$ICI/../core/tests/test_entrees.cpp" \
    "$E/bitboard.cpp" "$E/magic.cpp" "$E/board.cpp" "$E/movegen.cpp" "$E/zobrist.cpp" \
    "$E/eval.cpp" "$E/search.cpp" "$E/book.cpp" "$E/nnue.cpp"
for m in 768 k4 k8; do /tmp/test_entrees $m "$D/entrees_positions.txt" "$D/entrees_bullet_$m.txt"; done
