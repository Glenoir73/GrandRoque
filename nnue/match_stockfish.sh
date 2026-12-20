#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# match_stockfish.sh - Match de GrandRoque (plusieurs fils) contre la dernière version de
# Stockfish, avec fastchess. Le Stockfish officiel (build « universal » pour Linux, qui choisit
# lui-même le meilleur jeu d'instructions) est téléchargé une fois dans nnue/moteurs/stockfish-dernier.
#
#   ./match_stockfish.sh                         # 200 parties, 1'+1", GrandRoque 4 fils, Stockfish 1 fil
#   PARTIES=100 CADENCE=120+1 ./match_stockfish.sh
#   FILS_GR=8 FILS_SF=2 ./match_stockfish.sh
#
# Variables : MOTEUR (~/echecs-uci), FILS_GR (4), FILS_SF (1), CADENCE (60+1, en secondes),
# PARTIES (200, par paires : chaque ouverture jouée avec les deux couleurs), HASH (256 Mo par
# moteur), LIVRE (ouvertures.epd ; .epd ou .pgn), SYZYGY (dossier des tables, donné aux deux
# moteurs), MISE_A_JOUR=1 (retélécharger Stockfish), SIMULT (parties simultanées ; défaut :
# autant que de groupes de FILS_GR + FILS_SF cœurs PHYSIQUES, moins un, pour que chaque fil ait
# son cœur sans partage hyperthreading). La génération est gelée pendant le match.
#
# Attention au livre : ouvertures.epd est fait pour la génération, avec des positions souvent
# déséquilibrées (type UHO). Avec un tel livre, les écarts d'Elo sont fortement amplifiés et ne
# se comparent pas aux listes CCRL. Pour une mesure comparable, prendre un livre équilibré
# (8moves_v3.pgn, par exemple).
set -euo pipefail
ICI=$(cd "$(dirname "$0")" && pwd)
MOTEUR=${MOTEUR:-$HOME/echecs-uci}
FILS_GR=${FILS_GR:-4}
FILS_SF=${FILS_SF:-1}
CADENCE=${CADENCE:-60+1}
PARTIES=${PARTIES:-200}
HASH=${HASH:-256}
LIVRE=${LIVRE:-$ICI/ouvertures.epd}
SYZYGY=${SYZYGY:-}
SF="$ICI/moteurs/stockfish-dernier"
if [ -z "${FASTCHESS:-}" ]; then
    if [ -x "$ICI/fastchess/fastchess" ]; then FASTCHESS="$ICI/fastchess/fastchess"; else FASTCHESS=fastchess; fi
fi
[ -x "$MOTEUR" ] || { echo "moteur introuvable : $MOTEUR"; exit 1; }
[ -f "$LIVRE" ] || { echo "livre d'ouvertures introuvable : $LIVRE"; exit 1; }

# 1. Stockfish officiel, dernière version publiée
if [ ! -x "$SF" ] || [ "${MISE_A_JOUR:-0}" = 1 ]; then
    mkdir -p "$ICI/moteurs"
    TMP=$(mktemp -d)
    echo "téléchargement de la dernière version de Stockfish…"
    curl -fL --retry 3 -o "$TMP/sf.tar.gz" \
        https://github.com/official-stockfish/Stockfish/releases/latest/download/stockfish-linux-x86-64-universal.tar.gz
    tar -xzf "$TMP/sf.tar.gz" -C "$TMP"
    cp "$(find "$TMP" -type f -name 'stockfish-linux-*' ! -name '*.*' | head -1)" "$SF"
    chmod +x "$SF"
    rm -rf "$TMP"
fi
VERSION_SF=$(echo uci | "$SF" | awk '/^id name/{$1=$2=""; sub(/^  /,""); print; exit}')
VERSION_GR=$(echo uci | "$MOTEUR" | awk '/^id name/{$1=$2=""; sub(/^  /,""); print; exit}')

# 2. Parties simultanées : cœurs physiques (pas les fils hyperthreading), moins un
PAR_PARTIE=$(( FILS_GR + FILS_SF ))
COEURS=$(lscpu -p=CORE 2>/dev/null | grep -v '^#' | sort -u | wc -l)
[ "$COEURS" -ge 1 ] || COEURS=$(nproc)
SIMULT=${SIMULT:-$(( (COEURS - 1) / PAR_PARTIE ))}
[ "$SIMULT" -ge 1 ] || SIMULT=1
case "$LIVRE" in *.pgn) FORMAT_LIVRE=pgn ;; *) FORMAT_LIVRE=epd ;; esac

# 3. Génération gelée pendant le match (seulement les processus Python : les moteurs de la
#    génération attendent sans calculer), reprise à la fin même en cas d'arrêt
if pgrep -f gen_donnees.py >/dev/null; then
    pkill -STOP -f gen_donnees.py || true
    trap 'pkill -CONT -f gen_donnees.py || true; echo "génération reprise"' EXIT
    echo "génération gelée pendant le match"
fi

TB=()
[ -n "$SYZYGY" ] && TB=(option.SyzygyPath="$SYZYGY")
mkdir -p "$ICI/resultats_tests"
NOM="stockfish_$(date +%Y%m%d_%H%M)"
echo "$VERSION_GR ($FILS_GR fils) contre $VERSION_SF ($FILS_SF fil(s)), $CADENCE, $PARTIES parties, $SIMULT à la fois, livre $(basename "$LIVRE")"
"$FASTCHESS" \
    -engine cmd="$MOTEUR" name="GrandRoque" option.Threads="$FILS_GR" "${TB[@]}" \
    -engine cmd="$SF" name="Stockfish" option.Threads="$FILS_SF" "${TB[@]}" \
    -each tc="$CADENCE" option.Hash="$HASH" \
    -openings file="$LIVRE" format="$FORMAT_LIVRE" order=random \
    -rounds $(( PARTIES / 2 )) -games 2 -repeat -recover -concurrency "$SIMULT" \
    -pgnout file="$ICI/resultats_tests/$NOM.pgn" \
    2>&1 | tee "$ICI/resultats_tests/$NOM.log" | grep --line-buffered -E "^(Results of|Elo|Games|Score|Ptnml|LOS)"
echo "Résultats : resultats_tests/$NOM.log et .pgn"
