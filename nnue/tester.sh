#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# tester.sh - Compare deux versions du moteur par un test séquentiel (SPRT) avec fastchess :
# le test s'arrête de lui-même dès que le gain est prouvé (H1) ou réfuté (H0).
#
#   ./tester.sh <nom> "<options de B>" ["<options de A>"]
#
# A est la référence, B l'essai. Les options sont des « Nom=valeur » UCI séparés par des
# espaces ; le plus souvent, une même version du moteur avec une option d'essai :
#   ./tester.sh fut75 "FutCalme=75" "FutCalme=100"
# Deux exécutables différents : MOTEUR_A=… MOTEUR_B=… ./tester.sh nouveau_tri "" ""
#
# Variables (toutes facultatives) :
#   MOTEUR       moteur UCI des deux camps (défaut ~/echecs-uci) ; MOTEUR_A / MOTEUR_B séparément
#   CADENCE      8+0.08            ELO0 / ELO1   0 / 5 (gain visé : 5 Elo, typique d'un essai de recherche)
#   NOEUDS       nombre de nœuds par coup (« go nodes N ») au lieu d'une cadence : compare la qualité
#                de l'évaluation à recherche égale, indépendamment de la vitesse (ex. NOEUDS=20000)
#   MAX_PARTIES  6000 : au-delà, le test s'arrête « non concluant » (effet entre ELO0 et ELO1, soit
#                un changement quasi neutre : un SPRT pourrait alors durer des dizaines de milliers
#                de parties). 0 = pas de limite.
#   FILS         cœurs − 2         FASTCHESS     fastchess du dossier nnue, sinon celui du PATH
#   GRAINE       graine du tirage des ouvertures (défaut : une nouvelle à chaque test, tirée au
#                hasard et notée dans resultats_tests/<nom>.graine ; deux tests cumulés ont des ouvertures
#                différentes)
#   PAUSE_GEN=1  suspend la génération de positions (gen_donnees.py et Stockfish) pendant le
#                test et la reprend à la fin, même après Ctrl+C
#
# Résultats : resultats_tests/<nom>.log et .pgn. Suivi : grep -E "^(Elo|LLR)" resultats_tests/<nom>.log
set -euo pipefail
ICI=$(cd "$(dirname "$0")" && pwd)
NOM=${1:?nom du test}
OPTS_B=${2-}
OPTS_A=${3-}
MOTEUR=${MOTEUR:-$HOME/echecs-uci}
MOTEUR_A=${MOTEUR_A:-$MOTEUR}
MOTEUR_B=${MOTEUR_B:-$MOTEUR}
CADENCE=${CADENCE:-8+0.08}
NOEUDS=${NOEUDS:-}
if [ -n "$NOEUDS" ]; then LIMITE="tc=inf nodes=$NOEUDS"; CADENCE="$NOEUDS nœuds par coup"; else LIMITE="tc=$CADENCE"; fi
ELO0=${ELO0:-0}
ELO1=${ELO1:-5}
FILS=${FILS:-$(( $(nproc) - 2 ))}
MAX_PARTIES=${MAX_PARTIES:-6000}
GRAINE=${GRAINE:-$(od -An -N4 -tu4 /dev/urandom | tr -d ' ')}
if [ "$MAX_PARTIES" -gt 0 ]; then RONDES=$(( (MAX_PARTIES + 1) / 2 )); else RONDES=30000; fi
if [ -z "${FASTCHESS:-}" ]; then
    if [ -x "$ICI/fastchess/fastchess" ]; then FASTCHESS="$ICI/fastchess/fastchess"; else FASTCHESS=fastchess; fi
fi
LIVRE=${LIVRE:-$ICI/ouvertures.epd}
for m in "$MOTEUR_A" "$MOTEUR_B"; do [ -x "$m" ] || { echo "moteur introuvable : $m (variable MOTEUR)"; exit 1; }; done
[ -f "$LIVRE" ] || { echo "livre d'ouvertures introuvable : $LIVRE (variable LIVRE, voir extraire_ouvertures.py)"; exit 1; }
case "$LIVRE" in *.pgn) FORMAT_LIVRE=pgn ;; *) FORMAT_LIVRE=epd ;; esac   # livre EPD ou PGN (8moves_v3.pgn…)

# Options « Nom=valeur » -> arguments fastchess « option.Nom=valeur »
options() { local o; for o in $1; do printf 'option.%s ' "$o"; done; }
# Hash et Threads communs, sauf si un camp les fixe lui-même : fastchess applique les options de
# -each APRÈS celles de chaque moteur, et un « Threads=4 » de camp était écrasé par Threads=1.
COMMUN=""
case " $OPTS_A $OPTS_B " in *" Hash="*) ;; *) COMMUN="$COMMUN option.Hash=16" ;; esac
case " $OPTS_A $OPTS_B " in *" Threads="*) ;; *) COMMUN="$COMMUN option.Threads=1" ;; esac

if [ "${PAUSE_GEN:-0}" = 1 ]; then
    pkill -STOP -f gen_donnees.py || true
    pkill -STOP stockfish || true
    trap 'pkill -CONT stockfish || true; pkill -CONT -f gen_donnees.py || true; echo "génération reprise"' EXIT
    echo "génération suspendue pendant le test"
fi

mkdir -p "$ICI/resultats_tests"
echo "Test $NOM : B ($MOTEUR_B ${OPTS_B:-sans option}) contre A ($MOTEUR_A ${OPTS_A:-sans option}), $CADENCE, SPRT [$ELO0, $ELO1], graine $GRAINE" | tee "$ICI/resultats_tests/$NOM.graine"
# shellcheck disable=SC2046
"$FASTCHESS" \
    -engine cmd="$MOTEUR_B" name=B $(options "$OPTS_B") \
    -engine cmd="$MOTEUR_A" name=A $(options "$OPTS_A") \
    -each $LIMITE $COMMUN \
    -openings file="$LIVRE" format="$FORMAT_LIVRE" order=random -srand "$GRAINE" \
    -rounds "$RONDES" -repeat -recover -concurrency "$FILS" \
    -sprt elo0="$ELO0" elo1="$ELO1" alpha=0.05 beta=0.1 \
    -pgnout file="$ICI/resultats_tests/$NOM.pgn" \
    2>&1 | tee "$ICI/resultats_tests/$NOM.log" | grep --line-buffered -E "^(Elo|LLR|Games):|SPRT"

# Verdict : H0 / H1 si le SPRT a conclu, sinon « non concluant » à la limite de parties.
JOURNAL="$ICI/resultats_tests/$NOM.log"
if grep -qE "H[01] (was )?accepted" "$JOURNAL"; then
    echo "Verdict $NOM : $(grep -oE "H[01] (was )?accepted" "$JOURNAL" | tail -1)"
else
    echo "Verdict $NOM : NON CONCLUANT après $(grep -E "^Games:" "$JOURNAL" | tail -1 | grep -oE "Games: [0-9]+" | grep -oE "[0-9]+") parties"
    echo "  $(grep -E "^Elo:" "$JOURNAL" | tail -1)"
    echo "  Effet probablement entre $ELO0 et $ELO1 Elo : neutre, à garder seulement s'il simplifie ou accélère."
fi
