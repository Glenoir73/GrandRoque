// SPDX-License-Identifier: GPL-3.0-or-later
// Settings.h — Préférences de l'application
// Windows : HKCU\Software\QuidamTools\Echecs (registre) ; Linux : QSettings « QuidamTools/Echecs »
// (~/.config/QuidamTools/Echecs.conf). Mêmes clés qu'avant la nouvelle interface pour le niveau,
// le thème du damier, le pseudo et le serveur : les réglages existants sont repris tels quels.
#pragma once

#include <string>

struct Settings {
    int  themeMode = 0;         // 0 = Système, 1 = Clair, 2 = Sombre
    int  boardTheme = 0;        // index dans BOARD_THEMES (0 = Classique vert, comme la version web)
    int  level = 2;             // 0 Débutant, 1 Facile, 2 Moyen, 3 Avancé (Level de core/game)
    bool showCoords = true;     // lettres a–h et chiffres 1–8 dans les cases du bord
    bool showEval = true;       // carte « Évaluation » : score et barre d'avantage
    bool showBestMove = false;  // meilleur coup du moteur, affiché en continu (carte et échiquier)
    bool animate = true;        // animation des coups
    bool autoQueen = false;     // promotion directe en dame, sans choix
    bool sounds = true;
    bool flipped = false;       // vous jouez les Noirs (l'ordinateur a les Blancs)
    int  language = 0;          // 0 = Système, 1 = Français, 2 = English, 3 = Español, 4 = Deutsch, 5 = Italiano
    std::wstring onlinePseudo;  // pseudo du jeu en ligne (vide : demandé à la première connexion)
    std::wstring onlineServer;  // adresse de api.php (vide : serveur par défaut)

    void load();
    void save() const;
};
