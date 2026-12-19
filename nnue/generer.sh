#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# generer.sh - Génération de données propres (décembre 2026) : GrandRoque joue ET note, contre
# lui-même et des adversaires de forces variées, avec reprise des notes (gen_donnees.py).
#
#   cp ~/echecs-uci ~/gr-gen                         # copie à part : remplacer ~/echecs-uci pour
#                                                    # des tests ne dérange pas la génération
#   nohup ./generer.sh > generer.out 2>&1 &
#   python3 gen_donnees.py --bilan --sortie donnees_gr2   # score contre chaque adversaire
#
# Variables (avec leur valeur par défaut) :
#   N=20000            nœuds par coup de GrandRoque (budget choisi par comparer_notes.py)
#   N_<adversaire>     nœuds de cet adversaire (défaut N), par exemple N_berserk14=12000 pour le
#                      rendre moins fort : viser 25 à 75 % de score pour GrandRoque contre chacun
#   SORTIE=donnees_gr2 dossier de sortie (la génération reprend où elle en était)
#   POSITIONS=600000000, PROCESSUS=cœurs − 2, C960=0.1 (part de parties en Chess960)
#   SYZYGY=~/syzygy    tables de finales (arrêt des parties à 3 pièces) ; vide = sans
#   PYTHON=~/venv-echecs/bin/python (sinon python3)
#   GRAINE=1           graine du hasard (ouvertures, coups aléatoires, adversaires). Sur un AUTRE
#                      ordinateur, en prendre une autre (GRAINE=2…) : à nœuds fixes, les moteurs
#                      sont déterministes, la même graine rejouerait exactement les mêmes parties.
set -euo pipefail
cd "$(dirname "$0")"
N=${N:-20000}
SORTIE=${SORTIE:-donnees_gr2}
POSITIONS=${POSITIONS:-600000000}
PROCESSUS=${PROCESSUS:-$(( $(nproc) - 2 ))}
C960=${C960:-0.1}
SYZYGY=${SYZYGY-$HOME/syzygy}
GR=${GR:-$HOME/gr-gen}
M=${MOTEURS:-$PWD/moteurs}
PYTHON=${PYTHON:-$HOME/venv-echecs/bin/python}
GRAINE=${GRAINE:-1}
[ -x "$PYTHON" ] || PYTHON=python3
[ -x "$GR" ] || { echo "$GR absent : cp ~/echecs-uci $GR"; exit 1; }

# GrandRoque contre lui-même : deux entrées sur neuf (≈ 22 % des parties)
ADV=("soi1=$GR:$N" "soi2=$GR:$N")
for nom in halogen12 carp3 blackmarlin9 koivisto9 seer28 halogen16 berserk14; do
    [ -x "$M/$nom" ] || { echo "$nom absent : ./installer_moteurs.sh $nom"; exit 1; }
    var="N_$nom"
    ADV+=("$nom=$M/$nom:${!var:-$N}")
done

TB=()
if [ -n "$SYZYGY" ] && [ -d "$SYZYGY" ]; then TB=(--syzygy "$SYZYGY"); else echo "sans tables de finales"; fi

echo "GrandRoque à $N nœuds, $PROCESSUS processus, sortie $SORTIE, objectif $POSITIONS positions, graine $GRAINE"
printf '  adversaire %s\n' "${ADV[@]}"
# Priorité basse (nice 19, héritée par les moteurs) : un SPRT ou un match lancé à côté passe
# devant. Pour des mesures chronométrées propres, la suspendre quand même (PAUSE_GEN=1).
exec nice -n 19 "$PYTHON" gen_donnees.py --stockfish "$GR" --noeuds "$N" \
    --adversaires "${ADV[@]}" \
    --livre ouvertures.epd --chess960 "$C960" "${TB[@]}" \
    --processus "$PROCESSUS" --positions "$POSITIONS" --sortie "$SORTIE" --graine "$GRAINE"
