#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Banc d'essai de la couche commune (core/), compilable sur n'importe quelle plateforme.
# Il ne touche a rien de specifique a Windows ni a Android : c'est le filet de securite du
# code partage par les quatre versions.
set -e
cd "$(dirname "$0")"
../../nnue/reseau.sh   # réseau intégré (téléchargé s'il manque)
OUT="${TMPDIR:-/tmp}/test_core_echecs"
g++ -std=c++17 -O2 -pthread -o "$OUT" \
    test_game.cpp \
    ../game/game.cpp ../game/langue.cpp \
    ../engine/bitboard.cpp ../engine/magic.cpp ../engine/board.cpp ../engine/movegen.cpp \
    ../engine/zobrist.cpp ../engine/eval.cpp ../engine/search.cpp ../engine/book.cpp ../engine/nnue.cpp
"$OUT"

# Finales élémentaires : verdict exact de roi + pion contre roi, et le moteur doit MATER avec
# roi + dame et roi + tour contre roi (il tournait en rond jusqu'à la répétition).
g++ -std=c++17 -O2 -Wall -Wextra -o "${TMPDIR:-/tmp}/test_finales" \
    test_finales.cpp \
    ../engine/bitboard.cpp ../engine/magic.cpp ../engine/board.cpp ../engine/movegen.cpp \
    ../engine/zobrist.cpp ../engine/eval.cpp ../engine/search.cpp ../engine/book.cpp ../engine/nnue.cpp
"${TMPDIR:-/tmp}/test_finales"

# Évaluation NNUE : la mise à jour incrémentale des accumulateurs pendant la recherche doit
# donner exactement la même note qu'un recalcul complet (prises, promotions, en passant, roques,
# coup nul, retours en arrière). Réseau aléatoire : on teste la mécanique, pas la force.
g++ -std=c++17 -O2 -Wall -Wextra -o "${TMPDIR:-/tmp}/test_nnue" \
    test_nnue.cpp \
    ../engine/bitboard.cpp ../engine/magic.cpp ../engine/board.cpp ../engine/movegen.cpp \
    ../engine/zobrist.cpp ../engine/eval.cpp ../engine/search.cpp ../engine/book.cpp ../engine/nnue.cpp
for archi in 256 256x8 512 512x8 256x8k4 512x8k4 256x8k8 768x8k8 1024x8 1024x8k4 1024x8k8 1536x8k8 2048x8k4; do
    "${TMPDIR:-/tmp}/test_nnue" --aleatoire=$archi 150
done

# Numérotation des entrées du réseau : le moteur doit activer exactement les mêmes entrées que
# bullet à l'entraînement (cases, couleurs, seau du roi, symétrie). Référence produite par
# nnue/entrainement (programme « entrees »), voir nnue/verifier_entrees.sh.
g++ -std=c++17 -O2 -Wall -Wextra -o "${TMPDIR:-/tmp}/test_entrees" \
    test_entrees.cpp \
    ../engine/bitboard.cpp ../engine/magic.cpp ../engine/board.cpp ../engine/movegen.cpp \
    ../engine/zobrist.cpp ../engine/eval.cpp ../engine/search.cpp ../engine/book.cpp ../engine/nnue.cpp
for archi in 768 k4 k8; do
    "${TMPDIR:-/tmp}/test_entrees" $archi donnees/entrees_positions.txt donnees/entrees_bullet_$archi.txt
done

# L'aller-retour FEN : loadFEN puis toFEN doivent rendre la chaine EXACTE. L'export a ete
# ecrit pour l'adaptateur UCI, et une erreur de rangee ou de droit de roque y passerait
# inapercue — le moteur continuerait a jouer, depuis une autre position.
g++ -std=c++17 -O2 -Wall -Wextra -o "${TMPDIR:-/tmp}/test_fen" \
    test_fen.cpp \
    ../game/game.cpp ../game/langue.cpp \
    ../engine/bitboard.cpp ../engine/magic.cpp ../engine/board.cpp ../engine/movegen.cpp \
    ../engine/zobrist.cpp ../engine/eval.cpp ../engine/search.cpp ../engine/book.cpp ../engine/nnue.cpp
"${TMPDIR:-/tmp}/test_fen"

# Chess960 : hachage, FEN, suivi NNUE et restauration sur des parties aléatoires depuis les 960
# départs ; puis, si python-chess est installé, coups légaux et perft comparés aux siens.
g++ -std=c++17 -O2 -Wall -Wextra -o "${TMPDIR:-/tmp}/test_960" \
    test_960.cpp \
    ../game/game.cpp ../game/langue.cpp \
    ../engine/bitboard.cpp ../engine/magic.cpp ../engine/board.cpp ../engine/movegen.cpp \
    ../engine/zobrist.cpp ../engine/eval.cpp ../engine/search.cpp ../engine/book.cpp ../engine/nnue.cpp
"${TMPDIR:-/tmp}/test_960" marche
if python3 -c "import chess" 2>/dev/null; then
    python3 test_960.py "${TMPDIR:-/tmp}/test_960" 20
else
    echo "python-chess absent : comparaison Chess960 sautée (pip install chess)"
fi

# L'analyseur JSON, sous la locale « C » ET sous une locale a virgule decimale. Ce dernier
# point n'est pas du zele : l'analyseur lisait les nombres avec strtod, qui suit LC_NUMERIC, et
# un « "game_id":62, » lu en francais faisait rejeter la reponse entiere. Qt appelle
# setlocale(LC_ALL, "") : le defaut ne touchait donc que la version Linux, sur une machine
# francophone. On genere la locale si la machine ne l'a pas, plutot que de sauter le test.
if ! locale -a 2>/dev/null | grep -qiE '^fr_(FR|CH)\.(utf8|UTF-8)$'; then
    if command -v localedef >/dev/null; then
        REP_LOCALE="${TMPDIR:-/tmp}/echecs_locales"
        mkdir -p "$REP_LOCALE"
        localedef -i fr_FR -f UTF-8 "$REP_LOCALE/fr_FR.UTF-8" 2>/dev/null || true
        export LOCPATH="$REP_LOCALE"
    fi
fi
g++ -std=c++17 -O2 -Wall -Wextra -o "${TMPDIR:-/tmp}/test_json" test_json.cpp ../net/json.cpp
"${TMPDIR:-/tmp}/test_json"

# La lecture d'une reponse HTTP et le decodage par blocs : des fonctions pures, partagees par
# le transport du bot et celui de la version Qt. Un defaut y est passe inapercu des semaines,
# parce que `php -S` n'emet jamais de blocs la ou Apache en emet.
for T in test_http_reponse test_chunked; do
    g++ -std=c++17 -O2 -Wall -Wextra -o "${TMPDIR:-/tmp}/$T" "$T.cpp"
    "${TMPDIR:-/tmp}/$T"
done

# Le fil reseau, avec un transport factice. Depuis qu'il vit dans core/net/ et recoit son
# transport en parametre, il se compile et s'execute sans Windows et sans Qt.
OUT_RESEAU="${TMPDIR:-/tmp}/test_reseau_echecs"
g++ -std=c++17 -O2 -pthread -o "$OUT_RESEAU" \
    test_reseau.cpp \
    ../net/reseau.cpp ../net/online.cpp ../net/json.cpp \
    ../game/game.cpp ../game/langue.cpp \
    ../engine/bitboard.cpp ../engine/magic.cpp ../engine/board.cpp ../engine/movegen.cpp \
    ../engine/zobrist.cpp ../engine/eval.cpp ../engine/search.cpp ../engine/book.cpp ../engine/nnue.cpp
timeout 30 "$OUT_RESEAU"

echo
echo "Pour le fil reseau contre un VRAI serveur et un VRAI bot : core/tests/run_reseau_reel.sh"
