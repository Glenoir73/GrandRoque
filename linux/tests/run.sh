#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Ce que la version Qt peut verifier SANS Qt. Le reste du client — dessin, saisie, sockets —
# demande les en-tetes Qt et un serveur graphique ; c'est le compilateur de la machine de
# developpement qui en juge. Les parties isolees en fonctions pures, elles, se testent ici.
#
# La lecture HTTP et le decodage par blocs ont demenage dans core/tests/run.sh : ils servent
# aussi au bot, et un defaut de l'un etait un defaut de l'autre.
set -e
cd "$(dirname "$0")"
TMP="${TMPDIR:-/tmp}"

g++ -std=c++17 -O2 -Wall -Wextra -o "$TMP/test_langue_echecs" \
    test_langue.cpp ../../core/game/langue.cpp \
    ../../core/engine/bitboard.cpp ../../core/engine/magic.cpp
"$TMP/test_langue_echecs"

# Le moteur, sous ThreadSanitizer. Il garde son etat dans des variables globales (table de
# transposition, g_history, killers) : deux fils a l'interieur se corrompent mutuellement, et
# c'est ce qui faisait planter le client Qt au premier coup joue. Le test traverse le moteur
# sur deux fils serialises comme le fait l interface de bureau, et TSan doit rester muet.
# TSAN_OPTIONS fait echouer le processus des la premiere course signalee.
TSAN_OPTIONS="halt_on_error=1 exitcode=66" \
g++ -std=c++17 -O1 -g -fsanitize=thread -pthread -o "$TMP/test_moteur_echecs" \
    test_moteur_serialise.cpp \
    ../../core/game/game.cpp ../../core/game/langue.cpp ../../core/engine/*.cpp
TSAN_OPTIONS="halt_on_error=1 exitcode=66" "$TMP/test_moteur_echecs"

# Garde-fou contre l'ambiguite de surcharge qui a casse la premiere compilation : un helper
# local nomme T(Txt) entre en concurrence avec le 'const char* T(Txt)' de langue.h, parce
# qu'un namespace anonyme reste visible depuis l'espace englobant. On verifie que le motif
# FAUTIF ne compile pas et que le motif CORRIGE compile.
echo
echo "== GARDE-FOU : ambiguite de surcharge sur T(Txt) =="
cat > "$TMP/ambigu.cpp" <<'CPP'
#include "../../core/game/langue.h"
#include <string>
namespace { std::string T(Txt t) { return ::T(t); } }
int main() { return (int)T(Txt::Titre).size(); }
CPP
sed -i "s|\.\./\.\./core|$(cd ../../core && pwd)|" "$TMP/ambigu.cpp"
if g++ -std=c++17 -fsyntax-only "$TMP/ambigu.cpp" 2>/dev/null; then
    echo "  ECHEC le motif fautif compile : la garde ne detecte plus rien"
    exit 1
fi
echo "  ok   le motif fautif est bien rejete par le compilateur"

cat > "$TMP/corrige.cpp" <<'CPP'
#include "../../core/game/langue.h"
#include <string>
namespace { std::string Q(Txt t) { return ::T(t); } }
int main() { return (int)Q(Txt::Titre).size(); }
CPP
sed -i "s|\.\./\.\./core|$(cd ../../core && pwd)|" "$TMP/corrige.cpp"
g++ -std=c++17 -fsyntax-only "$TMP/corrige.cpp"
echo "  ok   le motif corrige (Q au lieu de T) compile"

# Et le vrai code ne doit plus contenir un seul appel T( non qualifie dans linux/src.
if grep -nP '(?<![\w:])T\(' ../src/*.cpp ../src/*.h | grep -v '^\S*:[0-9]*://'; then
    echo "  ECHEC un appel T( non qualifie subsiste dans linux/src"
    exit 1
fi
echo "  ok   aucun appel T( non qualifie dans linux/src"
