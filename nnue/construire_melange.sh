#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# construire_melange.sh - Jeu « maison » et mélange d'entraînement (décembre 2026).
#
#   1. convertit les dossiers encore en texte (donnees_gr, donnees_gr2, et donnees_gr3,
#      donnees_gr4… : générations d'autres ordinateurs) par preparer_donnees.sh ;
#   2. nouvelles.data : nos positions absentes de complet.data (donnees_s2_suite 113,4 M,
#      donnees_gr 41,4 M, donnees_gr2), entrelacées ;
#      propres.data : nos anciennes positions (donnees 800 M, donnees_s2 86,6 M, déjà dans
#      complet.data) + REPETER × nouvelles.data, entrelacées ;
#   3. entrainement.data : complet.data (11,87 Md) + propres.data, entrelacés.
#      Par tour du mélange : Leela 1 fois, nos anciennes données 2 fois (complet + propres),
#      les nouvelles REPETER fois. Avec REPETER=2 et ≈ 70 M de donnees_gr2 : ≈ 13,2 Md.
#
#   ./construire_melange.sh                    # tout
#   ETAPES="2 3" REPETER=3 ./construire_melange.sh  # sans reconvertir, nouvelles données × 3
#   VERIFIER=1 ./construire_melange.sh         # affiche les tailles et la part de nos données, sans rien écrire
#
# Variables : UTILS (chemin de bullet-utils, cherché sinon), REPETER (2), ETAPES (« 1 2 3 »),
# MEM (Mo pour le mélange de preparer_donnees.sh, 8000). Priorité basse (nice 19).
# Place : 32 octets par position (nouvelles.data ≈ 7 Go, propres.data ≈ 43 Go,
# entrainement.data ≈ 425 Go).
set -euo pipefail
cd "$(dirname "$0")"
REPETER=${REPETER:-2}
ETAPES=${ETAPES:-1 2 3}
MEM=${MEM:-8000}
if [ -z "${UTILS:-}" ]; then
    for c in bullet/target/release/bullet-utils ../bullet/target/release/bullet-utils \
             "$HOME/bullet/target/release/bullet-utils" "$HOME/echecs_suite/bullet/target/release/bullet-utils"; do
        [ -x "$c" ] && UTILS=$c && break
    done
fi
[ -n "${UTILS:-}" ] && [ -x "$UTILS" ] || { echo "bullet-utils introuvable : UTILS=/chemin/bullet-utils $0"; exit 1; }
renice -n 19 $$ >/dev/null 2>&1 || true

positions() { [ -f "$1" ] && echo $(( $(stat -c %s "$1") / 32 )) || echo 0; }
mio() { awk -v n="$1" 'BEGIN{printf "%.1f M", n/1e6}'; }

# Tous les dossiers donnees_gr* (donnees_gr, gr2, gr3…, un par ordinateur de génération)
GENERATIONS=(donnees_gr donnees_gr2)
for d in donnees_gr[3-9] donnees_gr[1-9][0-9]; do [ -d "$d" ] && GENERATIONS+=("$d"); done
SOURCES=(donnees_s2_suite/melange.data)
for d in "${GENERATIONS[@]}"; do SOURCES+=("$d/melange.data"); done
ANCIENNES=(donnees/melange.data donnees_s2/melange.data)
NOUVELLES=donnees_propres/nouvelles.data
PROPRES=donnees_propres/propres.data
FINAL=donnees/entrainement.data

if [ "${VERIFIER:-0}" = 1 ]; then
    total=0
    for s in "${SOURCES[@]}"; do n=$(positions "$s"); total=$((total + n)); echo "  $s : $(mio $n)"; done
    c=$(positions donnees/complet.data)
    dedans=0
    for s in "${ANCIENNES[@]}"; do dedans=$((dedans + $(positions "$s"))); done
    p=$(( dedans + REPETER * total ))
    f=$(( c + p ))
    echo "nouvelles : $(mio $total) ; anciennes : $(mio $dedans) ; propres (anciennes + $REPETER × nouvelles) : $(mio $p)"
    echo "mélange complet + propres : $(mio $f), nos données $(awk -v a=$((dedans + p)) -v b=$f 'BEGIN{printf "%.1f %%", 100*a/b}'), $(( f * 32 / 1000000000 )) Go"
    exit 0
fi

if [[ " $ETAPES " == *" 1 "* ]]; then
    for d in "${GENERATIONS[@]}"; do
        [ -d "$d" ] || continue
        echo "== conversion de $d"
        ./preparer_donnees.sh "$d" "$UTILS" "$MEM"
    done
fi

if [[ " $ETAPES " == *" 2 "* ]]; then
    mkdir -p donnees_propres
    presents=()
    for s in "${SOURCES[@]}"; do
        if [ -f "$s" ]; then presents+=("$s"); echo "  $s : $(mio $(positions "$s"))"
        else echo "  $s absent : ignoré"; fi
    done
    echo "== nouvelles.data"
    "$UTILS" interleave "${presents[@]}" --output "$NOUVELLES"
    echo "   $(mio $(positions "$NOUVELLES"))"
    # interleave lit chaque entrée séparément : des liens vers nouvelles.data pour la répéter
    entrees=()
    for s in "${ANCIENNES[@]}"; do
        [ -f "$s" ] || { echo "$s absent"; exit 1; }
        entrees+=("$s")
    done
    for i in $(seq 1 "$REPETER"); do
        ln -sf nouvelles.data "donnees_propres/nouvelles_$i.data"
        entrees+=("donnees_propres/nouvelles_$i.data")
    done
    echo "== propres.data : anciennes + $REPETER × nouvelles.data"
    "$UTILS" interleave "${entrees[@]}" --output "$PROPRES"
    echo "   $(mio $(positions "$PROPRES"))"
fi

if [[ " $ETAPES " == *" 3 "* ]]; then
    [ -f "$PROPRES" ] || { echo "$PROPRES absent : lancer d'abord les étapes 1 et 2"; exit 1; }
    echo "== entrainement.data : complet.data + propres.data"
    "$UTILS" interleave donnees/complet.data "$PROPRES" --output "$FINAL"
    echo "   $(mio $(positions "$FINAL")) → $FINAL"
fi
