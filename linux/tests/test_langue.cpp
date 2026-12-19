// SPDX-License-Identifier: GPL-3.0-or-later
// test_langue.cpp — Le choix de la langue sous Linux, sans Qt.
//
// Pourquoi ce test : la version Windows parcourt la liste ORDONNEE des langues preferees, et
// le commentaire de langue.cpp dit pourquoi — un systeme en allemand chez quelqu'un qui
// prefere le francais. QLocale ne rend qu'une locale et ignore LANGUAGE : sans le traitement
// de linux/src/langue_posix.h, les deux clients afficheraient des langues differentes au meme
// utilisateur, avec les memes reglages. Ce test verifie la parite.
#include "../src/langue_posix.h"

#include <cstdio>

static int echecs = 0;

static const char* nom(Langue l) {
    switch (l) {
        case Langue::FR: return "FR"; case Langue::EN: return "EN";
        case Langue::DE: return "DE"; case Langue::IT: return "IT";
        case Langue::ES: return "ES"; default: return "(rien)";
    }
}

static void attendre(Langue obtenu, Langue voulu, const char* quoi) {
    const bool ok = (obtenu == voulu);
    std::printf("  %-4s %s\n", ok ? "ok" : "ECHEC", quoi);
    if (!ok) { std::printf("       attendu %s, obtenu %s\n", nom(voulu), nom(obtenu)); ++echecs; }
}

int main() {
    std::printf("\n== CHOIX DE LA LANGUE (POSIX) ==\n");
    using namespace poslang;

    // Le cas suisse, qui est la raison d'etre de tout ceci : systeme en allemand, mais
    // l'utilisateur prefere le francais. Windows affiche FR ; Linux doit afficher FR aussi.
    attendre(choisir("fr_CH:fr:de", nullptr, nullptr, "de_CH.UTF-8"), Langue::FR,
             "LANGUAGE l'emporte sur LANG (le cas suisse)");

    attendre(depuisCode("fr_CH.UTF-8"), Langue::FR, "code avec pays et encodage");
    attendre(depuisCode("de-DE"),       Langue::DE, "code avec tiret");
    attendre(depuisCode("ES"),          Langue::ES, "code en majuscules");
    attendre(depuisCode("it"),          Langue::IT, "code nu");
    attendre(depuisCode("ja_JP.UTF-8"), Langue::NB, "langue inconnue signalee");
    attendre(depuisCode(""),            Langue::NB, "code vide signale");

    attendre(depuisListe("ja:ko:de:fr"), Langue::DE,
             "la premiere langue PRISE EN CHARGE de la liste, pas la premiere tout court");
    attendre(depuisListe("C:POSIX:fr"), Langue::FR,
             "C et POSIX ignores au profit de la suite");
    attendre(depuisListe("C"),      Langue::NB, "C seul ne donne pas de langue");
    attendre(depuisListe("ja:ko"),  Langue::NB, "liste sans langue connue");
    attendre(depuisListe(""),       Langue::NB, "liste vide");
    attendre(depuisListe("::fr::"), Langue::FR, "separateurs vides toleres");

    // Priorite entre variables, dans l'ordre de gettext.
    attendre(choisir(nullptr, "it_IT", "de_DE", "es_ES"), Langue::IT, "LC_ALL avant LC_MESSAGES");
    attendre(choisir(nullptr, nullptr, "de_DE", "es_ES"), Langue::DE, "LC_MESSAGES avant LANG");
    attendre(choisir(nullptr, nullptr, nullptr, "es_ES"), Langue::ES, "LANG en dernier");
    attendre(choisir("", "", "", "fr_FR"), Langue::FR,
             "une variable VIDE est ignoree comme si elle etait absente");
    attendre(choisir(nullptr, nullptr, nullptr, nullptr), Langue::NB,
             "aucune variable : l'appelant doit se replier");
    attendre(choisir("ja_JP", nullptr, nullptr, "fr_FR"), Langue::FR,
             "une LANGUAGE sans langue connue n'ecrase pas LANG");

    std::printf("\n%s (%d echec(s))\n",
                echecs == 0 ? "CHOIX DE LA LANGUE : OK" : "CHOIX DE LA LANGUE : ECHEC", echecs);
    return echecs == 0 ? 0 : 1;
}
