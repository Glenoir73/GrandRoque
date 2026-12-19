#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# match_ccrl.sh - Estime la cote CCRL Blitz du moteur : tournoi « gauntlet » contre les moteurs
# de moteurs_ccrl.txt (installer_moteurs.sh), aux conditions CCRL Blitz ramenées à cette machine.
#
#   ./match_ccrl.sh                  # calibration + tournoi (300 parties par adversaire)
#   RONDES=50 ./match_ccrl.sh        # essai rapide (100 parties par adversaire)
#   CADENCE=80+0.67 ./match_ccrl.sh  # cadence imposée, sans calibration
#   OPTIONS="Singuliere=0 NoeudsTemps=0" NOM=ccrl_sans ./match_ccrl.sh
#                                    # options UCI de notre moteur, résultats sous un autre nom
#
# Conditions CCRL Blitz : 2'+1" sur un i7-4770k (référence : bench de Stockfish 10, 1 917 886
# nœuds/s), un cœur, pas de ponder, livre d'ouvertures court. La cadence est divisée par le
# rapport de vitesse de cette machine, mesuré SOUS CHARGE (autant de bench simultanés que de
# parties simultanées : un cœur seul tourne plus vite que lorsque ses voisins travaillent).
# Tables de finales : SYZYGY=~/syzygy les donne à tous les moteurs (conditions CCRL : 3-4-5
# pièces, installer_tables.sh) ; sans SYZYGY, personne n'en a.
#
# Variables : MOTEUR (défaut ~/echecs-uci), RONDES (150 : × 2 couleurs = 300 parties par
# adversaire), FILS (cœurs − 2), CADENCE, LIVRE, FASTCHESS, OPTIONS (options UCI de notre moteur,
# « Nom=valeur » séparées par des espaces), NOM (nom des fichiers de résultats, défaut match_ccrl).
# La génération de positions est suspendue pendant le match et reprise à la fin.
set -euo pipefail
ICI=$(cd "$(dirname "$0")" && pwd)
MOTEUR=${MOTEUR:-$HOME/echecs-uci}
RONDES=${RONDES:-150}
FILS=${FILS:-$(( $(nproc) - 2 ))}
LIVRE=${LIVRE:-$ICI/ouvertures.epd}
NOM=${NOM:-match_ccrl}
OPTIONS=${OPTIONS:-}
SYZYGY=${SYZYGY:-}
COTES="$ICI/moteurs_ccrl.txt"
DEST="$ICI/moteurs"
if [ -z "${FASTCHESS:-}" ]; then
    if [ -x "$ICI/fastchess/fastchess" ]; then FASTCHESS="$ICI/fastchess/fastchess"; else FASTCHESS=fastchess; fi
fi
[ -x "$MOTEUR" ] || { echo "moteur introuvable : $MOTEUR"; exit 1; }
[ -f "$LIVRE" ] || { echo "livre d'ouvertures introuvable : $LIVRE"; exit 1; }

# Suspension de la génération : on ne vise QUE les Stockfish lancés par gen_donnees.py (les
# moteurs du match, Stockfish 10 compris, ne doivent pas être suspendus).
gen_pids() { for p in $(pgrep -f gen_donnees.py || true); do echo "$p"; pgrep -P "$p" || true; done; }
PIDS=$(gen_pids | tr '\n' ' ')
if [ -n "${PIDS// /}" ]; then
    kill -STOP $PIDS 2>/dev/null || true
    trap 'kill -CONT '"$PIDS"' 2>/dev/null || true; echo "génération reprise"' EXIT
    echo "génération suspendue pendant le match"
fi

# 1. Calibration de la cadence
if [ -z "${CADENCE:-}" ]; then
    [ -x "$DEST/stockfish10" ] || { echo "Stockfish 10 absent : ./installer_moteurs.sh stockfish10"; exit 1; }
    echo "Calibration : $FILS bench de Stockfish 10 simultanés…"
    TMP=$(mktemp -d)
    for i in $(seq 1 "$FILS"); do ("$DEST/stockfish10" bench > "$TMP/$i.txt" 2>&1) & done
    wait
    NPS=$(grep -h "Nodes/second" "$TMP"/*.txt | awk '{s += $NF; n++} END {printf "%d", s / n}')
    rm -rf "$TMP"
    CADENCE=$(awk -v nps="$NPS" 'BEGIN { r = nps / 1917886; printf "%.1f+%.2f", 120 / r, 1 / r }')
    echo "  $NPS nœuds/s par partie (i7-4770k : 1 917 886) → cadence $CADENCE (CCRL : 120+1)"
fi

# Tables de finales : chaque moteur est d'abord essayé avec elles sur quelques finales (sondage à
# la racine et après prises). Un moteur qui plante ou ne répond pas joue sans tables : sinon il
# perdrait toutes ses parties par déconnexion (cas de koivisto6), ce qui fausse la cote.
tables_ok() {
    local cmd=$1 sortie
    sortie=$( { printf "uci\nsetoption name SyzygyPath value %s\nisready\n" "$SYZYGY"
                for fen in "8/8/4k3/8/3PK3/8/8/1R5r w - - 0 1" "8/5k2/8/3r4/3PK3/2R5/8/7b w - - 0 1" \
                           "6k1/5ppp/8/8/8/8/5PPP/3R2K1 w - - 0 1"; do
                    printf "position fen %s\ngo movetime 1500\n" "$fen"; sleep 2
                done; printf "quit\n"; } | timeout 20 "$cmd" 2>&1 ) || true
    [ "$(grep -c '^bestmove' <<< "$sortie")" -ge 3 ]
}
tb() { [ -n "$SYZYGY" ] && echo "option.SyzygyPath=$SYZYGY"; }

# 2. Tournoi : le moteur contre chaque adversaire, jamais les adversaires entre eux
ENGINES=(-engine cmd="$MOTEUR" name=echecs $(tb))
for o in $OPTIONS; do
    case "$o" in *=*) ENGINES+=("option.${o%%=*}=${o#*=}") ;; *) echo "option invalide : $o (attendu Nom=valeur)"; exit 1 ;; esac
done
[ -n "$OPTIONS" ] && echo "Options du moteur : $OPTIONS"
while read -r nom cote _; do
    case "$nom" in ''|\#*) continue ;; esac
    [ -x "$DEST/$nom" ] || { echo "$nom absent : ./installer_moteurs.sh $nom"; exit 1; }
    if [ -n "$SYZYGY" ] && ! tables_ok "$DEST/$nom"; then
        echo "  $nom plante avec les tables de finales : il jouera sans"
        ENGINES+=(-engine cmd="$DEST/$nom" name="$nom")
    else
        ENGINES+=(-engine cmd="$DEST/$nom" name="$nom" $(tb))
    fi
    NB_ADV=$(( ${NB_ADV:-0} + 1 ))
done < "$COTES"

mkdir -p "$ICI/resultats_tests"
PGN="$ICI/resultats_tests/$NOM.pgn"
rm -f "$PGN"
NB=$(( NB_ADV * RONDES * 2 ))
echo "Tournoi : $NB parties à $CADENCE, $FILS simultanées. Suivi : tail -f resultats_tests/$NOM.log"
"$FASTCHESS" "${ENGINES[@]}" \
    -tournament gauntlet -seeds 1 \
    -each tc="$CADENCE" option.Hash=64 option.Threads=1 \
    -openings file="$LIVRE" format=epd order=random \
    -rounds "$RONDES" -games 2 -repeat -recover -concurrency "$FILS" \
    -pgnout file="$PGN" \
    > "$ICI/resultats_tests/$NOM.log" 2>&1 || true

# 3. Cote estimée
echo
python3 "$ICI/cote_ccrl.py" "$PGN" "$COTES" --moteur echecs | tee "$ICI/resultats_tests/${NOM}_cote.txt"
