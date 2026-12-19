#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# installer_moteurs.sh - Installe les moteurs de référence pour estimer la cote CCRL Blitz
# (match_ccrl.sh) : chaque moteur dans la version EXACTE classée sur la liste CCRL, compilée
# pour le processeur de cette machine, plus Stockfish 10 pour la calibration de la cadence.
#
#   ./installer_moteurs.sh            # installe tout dans nnue/moteurs/
#   ./installer_moteurs.sh weiss13    # un seul moteur
#
# Cotes CCRL Blitz 2'+1" (1 cœur), liste du 21 novembre 2026 : voir moteurs_ccrl.txt.
# Les anciennes versions ne compilent plus telles quelles avec un GCC récent (en-têtes
# manquants, avertissements traités en erreurs) : les corrections sont faites à la compilation,
# sans toucher au jeu des moteurs.
set -euo pipefail
ICI=$(cd "$(dirname "$0")" && pwd)
DEST="$ICI/moteurs"
SRC="$DEST/sources"
mkdir -p "$DEST" "$SRC"
JOBS=$(nproc)

recuperer() {   # recuperer <dépôt GitHub> <tag> <dossier>
    if [ ! -d "$SRC/$3" ]; then
        echo "  téléchargement de $1 ($2)"
        git -c advice.detachedHead=false clone -q --depth 1 --branch "$2" "https://github.com/$1" "$SRC/$3"
    fi
}

verifier() {    # verifier <exécutable> : le moteur répond-il en UCI ?
    local r
    r=$( (printf "uci\nisready\nposition startpos\ngo depth 8\n"; sleep 3; echo quit) | timeout 10 "$1" 2>/dev/null | grep -c "^bestmove" || true)
    if [ "$r" -ge 1 ]; then echo "  OK : $1"; else echo "  ÉCHEC : $1 ne répond pas"; return 1; fi
}

installer() {
    case "$1" in
    stockfish10)
        recuperer official-stockfish/Stockfish sf_10 sf10
        (cd "$SRC/sf10/src" && make -s build ARCH=x86-64-modern -j"$JOBS" >/dev/null)
        cp "$SRC/sf10/src/stockfish" "$DEST/stockfish10" ;;
    koivisto3)
        recuperer Luecx/Koivisto v3.0 koivisto3
        mkdir -p "$SRC/koivisto3/build"
        (cd "$SRC/koivisto3/build" && cmake .. -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_CXX_FLAGS="-include cstring -include cstdint" >/dev/null && make -s -j"$JOBS" >/dev/null)
        cp "$SRC/koivisto3/build/Koivisto" "$DEST/koivisto3" ;;
    stash28|stash32|stash37)
        local v=${1#stash}
        recuperer mhouppin/stash-bot "v$v.0" "$1"
        sed -i 's/ -Werror//' "$SRC/$1/src/Makefile"
        (cd "$SRC/$1/src" && make -s clean >/dev/null 2>&1; make -s -j"$JOBS" native=yes >/dev/null)
        # L'exécutable s'appelle stash-bot jusqu'à la v3x, puis stash
        if [ -x "$SRC/$1/src/stash" ]; then cp "$SRC/$1/src/stash" "$DEST/$1"; else cp "$SRC/$1/src/stash-bot" "$DEST/$1"; fi ;;
    weiss13|weiss20)
        local v=${1#weiss}
        recuperer TerjeKir/weiss "v${v:0:1}.${v:1}" "$1"
        sed -i 's/ -Werror//' "$SRC/$1/src/makefile"
        (cd "$SRC/$1/src" && make -s -j"$JOBS" >/dev/null)
        cp "$SRC/$1/src/weiss" "$DEST/$1" ;;
    halogen10)
        # Réseau epoch250.net inclus dans le dépôt
        recuperer KierenP/Halogen v10 halogen10
        (cd "$SRC/halogen10/Halogen/src" && make -s default -j"$JOBS" CC="g++ -include cstdint -include cstring" >/dev/null)
        cp "$SRC/halogen10/Halogen/src/Halogen" "$DEST/halogen10" ;;
    halogen12)
        recuperer KierenP/Halogen v12 halogen12
        mkdir -p "$SRC/halogen12/build"
        [ -s "$SRC/halogen12/build/0a11ed39.nn" ] && [ "$(stat -c %s "$SRC/halogen12/build/0a11ed39.nn")" -gt 100000 ] || \
            curl -sSL -o "$SRC/halogen12/build/0a11ed39.nn" \
            https://raw.githubusercontent.com/KierenP/Halogen-Networks/414f007e25168fab573c9b938acb198e4e1b66d4/0a11ed39.nn
        (cd "$SRC/halogen12/src" && make -s -j"$JOBS" native >/dev/null)
        cp "$SRC/halogen12/bin/Halogen-native" "$DEST/halogen12" ;;
    koivisto6)
        # Réseau dans le sous-module « networks » (dépôt KoivistoNetworks)
        recuperer Luecx/Koivisto v6.0 koivisto6
        (cd "$SRC/koivisto6" && git -c advice.detachedHead=false submodule update --init --depth 1 >/dev/null 2>&1)
        (cd "$SRC/koivisto6/src_files" && make -s -j"$JOBS" native >/dev/null)
        cp "$SRC/koivisto6/bin/Koivisto_6.0-x64-linux-native" "$DEST/koivisto6" ;;
    igel305)
        # Réseau publié avec la version (page des versions GitHub)
        recuperer vshcherbyna/igel 3.0.5 igel305
        (cd "$SRC/igel305" && git -c advice.detachedHead=false submodule update --init --recursive --depth 1 >/dev/null 2>&1)
        [ -s "$SRC/igel305/network_file" ] || curl -sSL -o "$SRC/igel305/network_file" \
            https://github.com/vshcherbyna/igel/releases/download/3.0.5/ign-1-d593efbd
        (cd "$SRC/igel305" && cmake -DEVALFILE=network_file -DEVAL_NNUE=1 -DUSE_AVX2=1 -D_BTYPE=1 \
            -DSYZYGY_SUPPORT=TRUE -DCMAKE_CXX_FLAGS="-include cstdint -include cstring" . >/dev/null \
            && make -s -j"$JOBS" igel >/dev/null)
        cp "$SRC/igel305/igel" "$DEST/igel305" ;;
    halogen11)
        # Réseau d7d569e5.nn téléchargé à part (le lien du Makefile passe par une redirection)
        recuperer KierenP/Halogen v11 halogen11
        [ -s "$SRC/halogen11/src/d7d569e5.nn" ] && [ "$(stat -c %s "$SRC/halogen11/src/d7d569e5.nn")" -gt 100000 ] || \
            curl -sSL -o "$SRC/halogen11/src/d7d569e5.nn" \
            https://raw.githubusercontent.com/KierenP/Halogen-Networks/6f6b5ec1436bf19212fa1667c1962871d51a7fb0/d7d569e5.nn
        (cd "$SRC/halogen11/src" && make -s -j"$JOBS" native CXX="g++ -include cstdint -include cstring" >/dev/null)
        cp "$SRC/halogen11/bin/Halogen-native.exe" "$DEST/halogen11" ;;
    # --- Adversaires plus forts (décembre 2026), procédures vérifiées le 13 décembre ---
    carp3)
        recuperer dede1751/carp v3.0.1 carp3
        (cd "$SRC/carp3" && cargo rustc -r -p carp --bins -j "$JOBS" -- -C target-cpu=native --emit link=Carp >/dev/null 2>&1)
        cp "$SRC/carp3/Carp" "$DEST/carp3" ;;
    blackmarlin9)
        # Réseau rangé par Git LFS : sans git-lfs, le dépôt n'en contient qu'un pointeur de 133 octets
        recuperer jnlt3/blackmarlin 9.0 blackmarlin9
        if [ "$(stat -c %s "$SRC/blackmarlin9/nn/default.bin")" -lt 100000 ]; then
            curl -fsSL -o "$SRC/blackmarlin9/nn/default.bin" \
                https://media.githubusercontent.com/media/jnlt3/blackmarlin/9.0/nn/default.bin
            touch "$SRC/blackmarlin9/build.rs"
        fi
        (cd "$SRC/blackmarlin9" && cargo rustc --release -j "$JOBS" -- -C target-cpu=native --emit link=BlackMarlin >/dev/null 2>&1)
        cp "$SRC/blackmarlin9/BlackMarlin" "$DEST/blackmarlin9" ;;
    koivisto9)
        # Réseau dans le sous-module « networks » (gros dépôt : --depth 1)
        recuperer Luecx/Koivisto v9.0 koivisto9
        (cd "$SRC/koivisto9" && git -c advice.detachedHead=false submodule update --init --depth 1 >/dev/null 2>&1)
        (cd "$SRC/koivisto9/src_files" && make -s -j"$JOBS" native >/dev/null)
        cp "$(ls -t "$SRC"/koivisto9/bin/Koivisto* | head -1)" "$DEST/koivisto9" ;;
    seer28)
        # Réseau publié à part (dépôt seer-training)
        recuperer connormcmonigle/seer-nnue v2.8.0 seer28
        [ -s "$SRC/seer28/build/eval.bin" ] || curl -fsSL -o "$SRC/seer28/build/eval.bin" \
            https://github.com/connormcmonigle/seer-training/releases/download/0x35ddef41/q0x35ddef41.bin
        (cd "$SRC/seer28/build" && make -s -j"$JOBS" pgo EVALFILE=eval.bin >/dev/null 2>&1)
        cp "$SRC/seer28/build/seer" "$DEST/seer28" ;;
    halogen16)
        recuperer KierenP/Halogen v16 halogen16
        (cd "$SRC/halogen16/src" && make -s -j"$JOBS" >/dev/null 2>&1)
        cp "$(ls -t "$SRC"/halogen16/bin/Halogen* | head -1)" "$DEST/halogen16" ;;
    berserk14)
        recuperer jhonnold/berserk 14 berserk14
        # cible pgo (compilation guidée par profil, comme les versions officielles), pas build
        (cd "$SRC/berserk14/src" && make -s -j"$JOBS" pgo CC="$(command -v clang || echo gcc)" >/dev/null 2>&1)
        cp "$SRC/berserk14/src/berserk" "$DEST/berserk14" ;;
    *) echo "moteur inconnu : $1"; exit 1 ;;
    esac
    verifier "$DEST/$1"
}

LISTE=${*:-stockfish10 $(grep -vE "^\s*(#|$)" "$ICI/moteurs_ccrl.txt" | awk '{print $1}' | tr "\n" " ")}
for m in $LISTE; do
    echo "== $m"
    if ! installer "$m" > "$SRC/$m.log" 2>&1; then
        tail -20 "$SRC/$m.log"; echo "ÉCHEC de $m (journal : $SRC/$m.log)"; exit 1
    fi
    grep -E "téléchargement|OK :" "$SRC/$m.log"
done
echo
echo "Moteurs installés dans $DEST. Cotes : $ICI/moteurs_ccrl.txt. Match : ./match_ccrl.sh"
