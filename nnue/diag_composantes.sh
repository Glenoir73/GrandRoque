#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# diag_composantes.sh - Chaque composante de la recherche désactivée, contre la recherche par
# défaut (SPRT de tester.sh, un test après l'autre). Option Desactiver : somme de bits, voir
# core/engine/recherche.inc.
#   Diagnostic (défaut, bornes [0, 5]) : une variante qui GAGNE désigne une composante mal réglée
#   ou fausse.
#   Simplification (ELO0=-5 ELO1=0) : H1 = la composante peut être retirée sans perte mesurable.
#   ELO0=-5 ELO1=0 PAUSE_GEN=1 nohup ./diag_composantes.sh > diag.out 2>&1 &
#   ./diag_composantes.sh raz iir nulcut      # seulement ces composantes
# Journaux : resultats_tests/sans_<nom>.log.
cd "$(dirname "$0")"
TOUTES=("rfp:Desactiver=2" "lmp:Desactiver=32" "futcalme:Desactiver=64" "see:Desactiver=256"
        "sing:Desactiver=1024" "lmrstats:Desactiver=2048" "iir:Desactiver=8" "nulcut:Desactiver=4"
        "raz:Desactiver=1" "probcut:Desactiver=16" "futprise:Desactiver=512" "qsfut:Desactiver=8192"
        "qssee:Desactiver=65536" "plus:Desactiver=4096" "nulverif:NulVerif=0" "echectri:EchecTri=0")
for x in "${TOUTES[@]}"; do
    nom=${x%%:*}; opt=${x#*:}
    if [ $# -gt 0 ] && [[ " $* " != *" $nom "* ]]; then continue; fi
    echo "=== $nom ($opt) : $(date)"
    ./tester.sh "sans_$nom" "$opt" ""
done
echo "=== fini : $(date)"
