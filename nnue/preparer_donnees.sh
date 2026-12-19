#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# preparer_donnees.sh - Convertit les fichiers texte de gen_donnees.py au format de bullet,
# mélange chaque fichier puis les entrelace en un seul fichier d'entraînement.
#
#   ./preparer_donnees.sh <dossier des données> <chemin de bullet-utils> [Mo de mémoire pour le mélange]
#
# Résultat : <dossier>/melange.data (32 octets par position)
# Peut être lancé pendant que gen_donnees.py tourne encore (seules les lignes complètes sont prises).
# CONTROLE=0 saute la vérification ligne à ligne (copie temporaire de la taille du texte) : seulement
# pour des fichiers forcément bien formés, comme ceux de « binpack harmoniser ».
set -euo pipefail
DOSSIER=${1:?dossier des données}
UTILS=${2:?chemin de bullet-utils}
MEM=${3:-8000}

# Une ligne valide : FEN complète (6 champs) | note entière | 1.0, 0.5 ou 0.0
MOTIF='^[pnbrqkPNBRQK1-8]+(/[pnbrqkPNBRQK1-8]+){7} [wb] (-|[KQkq]+) (-|[a-h][36]) [0-9]+ [0-9]+ [|] -?[0-9]+ [|] (1[.]0|0[.]5|0[.]0)$'

melanges=()
for f in "$DOSSIER"/donnees_*.txt; do
    base=${f%.txt}
    echo "== $f"
    # La génération peut encore tourner : on ne garde que les lignes complètes, et bien formées
    # (« FEN | note | résultat ») — si deux générations ont écrit en même temps dans le même
    # fichier, des morceaux de lignes mélangés feraient sinon échouer la conversion.
    if [ "${CONTROLE:-1}" = 0 ]; then
        "$UTILS" convert --from text --input "$f" --output "$base.data"
    else
        head -n "$(wc -l < "$f")" "$f" | LC_ALL=C grep -aE "$MOTIF" > "$base.complet" || true
        total=$(wc -l < "$f"); gardees=$(wc -l < "$base.complet")
        [ "$total" -ne "$gardees" ] && echo "   $(( total - gardees )) ligne(s) mal formée(s) écartée(s)"
        "$UTILS" convert --from text --input "$base.complet" --output "$base.data"
        rm -f "$base.complet"
    fi
    "$UTILS" shuffle --input "$base.data" --output "$base.melange" --mem-used-mb "$MEM"
    rm -f "$base.data"
    melanges+=("$base.melange")
done
if [ ${#melanges[@]} -eq 1 ]; then
    # Un seul fichier (déjà mélangé) : interleave exige au moins deux entrées
    mv "${melanges[0]}" "$DOSSIER/melange.data"
else
    "$UTILS" interleave "${melanges[@]}" --output "$DOSSIER/melange.data"
    rm -f "${melanges[@]}"
fi
echo
echo "Prêt : $DOSSIER/melange.data ($(( $(stat -c %s "$DOSSIER/melange.data") / 32 )) positions)"
