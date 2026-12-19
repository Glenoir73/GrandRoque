#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# A SOURCER, pas a executer. Determine une locale a VIRGULE DECIMALE et la publie dans
# $LOCALE_FR, en la generant si la machine ne l'a pas. Elle n'est PAS appliquee au shell
# courant — cela ferait rouspeter bash sans rien apporter — mais passee aux binaires par env.
#
# POURQUOI LES BANCS D'ESSAI TOURNENT EN FRANCAIS
# L'analyseur JSON lisait les nombres avec strtod, qui depend de LC_NUMERIC. En francais, le
# separateur decimal est la virgule : sur « "game_id":62, » la glibc consommait la virgule, et
# l'analyseur rejetait la reponse entiere. Qt appelle setlocale(LC_ALL, "") a la construction
# de QApplication, si bien que le defaut ne touchait que la version Linux sur une machine
# francophone — et aucun banc d'essai ne le voyait, tous tournant en locale « C ».
LOCALE_FR=""
for L in fr_FR.UTF-8 fr_CH.UTF-8 fr_FR.utf8; do
    if locale -a 2>/dev/null | grep -qx "$L"; then LOCALE_FR="$L"; break; fi
done
if [ -z "$LOCALE_FR" ] && command -v localedef >/dev/null 2>&1; then
    REP_LOCALE="${TMPDIR:-/tmp}/echecs_locales"
    mkdir -p "$REP_LOCALE"
    [ -d "$REP_LOCALE/fr_FR.UTF-8" ] || \
        localedef -i fr_FR -f UTF-8 "$REP_LOCALE/fr_FR.UTF-8" >/dev/null 2>&1 || true
    if [ -d "$REP_LOCALE/fr_FR.UTF-8" ]; then
        export LOCPATH="$REP_LOCALE"
        LOCALE_FR="fr_FR.UTF-8"
    fi
fi
# Prefixe pret a l'emploi : "${PREFIXE_FR[@]}" devant la commande a lancer.
if [ -n "$LOCALE_FR" ]; then
    PREFIXE_FR=(env "LC_ALL=$LOCALE_FR")
    echo "locale des binaires testes : $LOCALE_FR"
else
    PREFIXE_FR=(env)
    echo "locale des binaires testes : C -- ATTENTION, le cas francais n'est pas couvert"
fi
