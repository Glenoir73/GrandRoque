#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# reseau.sh - Prépare le réseau NNUE intégré (core/engine/nnue_reseau.inc) avant une compilation.
#
# Le réseau est dans le dépôt (reseau/<nom>.bin, décrit par reseau/reseau.txt : nom, échelle,
# empreinte SHA-256). Le fichier généré, 73 Mo de texte, n'est pas dans Git. Si nnue_reseau.inc
# existe déjà pour ce réseau, rien n'est fait ; sinon l'empreinte est vérifiée et le réseau intégré
# par nnue/integrer_reseau.py. --force régénère dans tous les cas. Appelé par les scripts de
# compilation (uci/build.sh, publier.sh, build_windows.sh, web/build_wasm.sh, CMake…).
set -euo pipefail
ICI=$(cd "$(dirname "$0")" && pwd)
RACINE=$(dirname "$ICI")
INC="$RACINE/core/engine/nnue_reseau.inc"
read -r NOM ECHELLE SHA < <(grep -v '^#' "$RACINE/reseau/reseau.txt" | grep . | head -1)
if [ "${1:-}" != "--force" ] && [ -f "$INC" ] && grep -q "NNUE_NOM_INTEGRE = \"$NOM\"" "$INC"; then
    exit 0
fi
BIN="$RACINE/reseau/$NOM"
[ -f "$BIN" ] || { echo "réseau absent : $BIN"; exit 1; }
CALCULE=$(sha256sum "$BIN" | cut -d' ' -f1)
if [ "$CALCULE" != "$SHA" ]; then
    echo "empreinte inattendue pour $BIN : $CALCULE (attendu $SHA)"; exit 1
fi
python3 "$ICI/integrer_reseau.py" "$BIN" "$ECHELLE"
