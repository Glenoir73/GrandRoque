#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# installer_tables.sh - Télécharge les tables de finales Syzygy à 3, 4 et 5 pièces (145 finales,
# 290 fichiers, ≈ 940 Mo) dans ~/syzygy (ou le dossier donné). Relançable : reprend là où il s'est arrêté.
# La liste des fichiers est générée localement (le miroir Lichess n'affiche plus d'index) ;
# chaque fichier est pris sur Lichess, puis sur sesse.net en secours.
#
#   ./installer_tables.sh              # dans ~/syzygy
#   ./installer_tables.sh /data/tb     # ailleurs
set -uo pipefail
DEST="${1:-$HOME/syzygy}"
MIROIRS=(https://tablebase.lichess.ovh/tables/standard/3-4-5/ http://tablebase.sesse.net/syzygy/3-4-5/)
mkdir -p "$DEST"; cd "$DEST" || exit 1

# Noms canoniques Syzygy : camp fort à gauche, pièces dans l'ordre Q R B N P.
liste() {
    local P=(Q R B N P) a b c
    for ((a=0;a<5;a++)); do echo "K${P[a]}vK"
        for ((b=a;b<5;b++)); do echo "K${P[a]}${P[b]}vK"; echo "K${P[a]}vK${P[b]}"
            for ((c=b;c<5;c++)); do echo "K${P[a]}${P[b]}${P[c]}vK"; done
            for ((c=0;c<5;c++)); do echo "K${P[a]}${P[b]}vK${P[c]}"; done
        done
    done
}
FICHIERS=$(liste | sort -u | sed 's/$/.rtbw/; p; s/rtbw$/rtbz/')
N=$(echo "$FICHIERS" | wc -l)
echo "$N fichiers à récupérer dans $DEST (≈ 940 Mo)…"

i=0; echecs=0
for f in $FICHIERS; do
    i=$((i+1))
    [ -s "$f" ] && continue                                   # déjà complet
    printf "[%3d/%d] %s\n" "$i" "$N" "$f"
    ok=0
    for m in "${MIROIRS[@]}"; do
        if wget -q -c "$m$f" -O "$f.tmp" && [ -s "$f.tmp" ]; then mv "$f.tmp" "$f"; ok=1; break; fi
        rm -f "$f.tmp"
    done
    [ $ok = 1 ] || { echo "   échec sur tous les miroirs"; echecs=$((echecs+1)); }
done

echo "$(ls *.rtbw 2>/dev/null | wc -l)/145 tables WDL, $(ls *.rtbz 2>/dev/null | wc -l)/145 tables DTZ, $(du -sh . | cut -f1)"
[ $echecs = 0 ] || echo "$echecs échecs : relancez le script pour réessayer."
echo "Vérification : $(printf "uci\nsetoption name SyzygyPath value $DEST\nquit\n" | ~/echecs-uci 2>/dev/null | grep -i syzygy || echo '~/echecs-uci absent')"
