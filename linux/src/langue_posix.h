// SPDX-License-Identifier: GPL-3.0-or-later
// langue_posix.h — Choix de la langue d'interface sous Linux, en fonction pure.
//
// POURQUOI PAS SIMPLEMENT QLocale::system()
// QLocale ne rend qu'UNE locale — celle de LC_MESSAGES ou de LANG. Or le client Windows fait
// expres autre chose : il parcourt la liste ORDONNEE des langues preferees
// (GetUserPreferredUILanguages), parce qu'un utilisateur suisse peut avoir un systeme en
// allemand tout en preferant le francais. Sous Linux, cette liste ordonnee existe aussi :
// c'est la variable LANGUAGE, dont les entrees sont separees par des deux-points
// (« fr_CH:fr:de »), et que QLocale ignore.
//
// Sans ce traitement, un bureau en allemand avec LANGUAGE=fr:de afficherait l'interface en
// allemand sous Linux et en francais sous Windows, pour le meme utilisateur et le meme
// reglage. La fonction ci-dessous retablit la parite.
//
// Elle est volontairement pure — des chaines en entree, une Langue en sortie, aucun appel
// systeme, aucun Qt — pour etre testable avec g++ seul : linux/tests/run.sh.
#pragma once

#include "../../core/game/langue.h"

#include <string>

namespace poslang {

// Rend la langue correspondant a un code de locale (« fr », « fr_CH.UTF-8 », « de-DE »), ou
// Langue::NB si aucune ne correspond. NB sert ici de « rien trouve » : ce n'est pas une
// langue, c'est le compteur de l'enumeration.
inline Langue depuisCode(const std::string& entree) {
    // On ne garde que les deux premieres lettres : le pays et l'encodage ne nous concernent
    // pas. « fr_CH.UTF-8 », « fr-CH » et « fr » doivent donner le meme resultat.
    std::string code;
    for (char c : entree) {
        if (c == '_' || c == '-' || c == '.' || c == '@') break;
        if (c >= 'A' && c <= 'Z') code += (char)(c - 'A' + 'a');
        else                      code += c;
        if (code.size() == 2) break;
    }
    if (code == "fr") return Langue::FR;
    if (code == "en") return Langue::EN;
    if (code == "de") return Langue::DE;
    if (code == "it") return Langue::IT;
    if (code == "es") return Langue::ES;
    return Langue::NB;
}

// Parcourt une liste separee par des deux-points et rend la PREMIERE langue prise en charge.
// C'est l'equivalent exact de la boucle de GetUserPreferredUILanguages cote Windows.
inline Langue depuisListe(const std::string& liste) {
    std::size_t i = 0;
    while (i <= liste.size()) {
        const std::size_t j = liste.find(':', i);
        const std::string entree = liste.substr(i, (j == std::string::npos ? liste.size() : j) - i);
        if (!entree.empty()) {
            // « C » et « POSIX » ne sont pas des langues : les ignorer plutot que de les
            // laisser gagner sur une entree utile qui les suit.
            if (entree != "C" && entree != "POSIX") {
                const Langue l = depuisCode(entree);
                if (l != Langue::NB) return l;
            }
        }
        if (j == std::string::npos) break;
        i = j + 1;
    }
    return Langue::NB;
}

// Les variables, dans l'ordre de priorite que respectent gettext et les outils GNU :
// LANGUAGE (liste ordonnee) l'emporte, puis LC_ALL, LC_MESSAGES, et enfin LANG.
// Un pointeur nul vaut « variable absente » ; une chaine vide vaut « variable vide », que la
// convention POSIX demande d'ignorer comme si elle etait absente.
inline Langue choisir(const char* language, const char* lcAll,
                      const char* lcMessages, const char* lang) {
    for (const char* v : { language, lcAll, lcMessages, lang }) {
        if (!v || !*v) continue;
        const Langue l = depuisListe(v);
        if (l != Langue::NB) return l;
    }
    return Langue::NB;
}

} // namespace poslang
