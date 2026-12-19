// SPDX-License-Identifier: GPL-3.0-or-later
// AppCore.h — Interface du jeu, commune à Windows et Linux
//
// Toute la mise en page, le dessin et la logique (partie, IA, analyse, jeu en ligne) sont dans
// AppCore.cpp. La plateforme fournit une toile (Gfx.h) et des services (Host.h), puis transmet
// les événements : souris, clavier, minuteries, redessin.
#pragma once

#include "Gfx.h"
#include "Host.h"

#include <memory>

namespace ui {

// Zone de la barre de titre sous la souris (barre de titre dessinée par l'application)
enum class CaptionHit { Client, Caption, Minimize, Maximize, Close };

class AppCore {
public:
    AppCore(Host& host, Canvas& canvas);
    ~AppCore();
    AppCore(const AppCore&) = delete;
    AppCore& operator=(const AppCore&) = delete;

    void start();                       // la fenêtre existe : thème, minuteries, chargements
    void shutdown();                    // avant la fermeture : quitte le jeu en ligne, enregistre
    void render();                      // dessine tout sur la toile (entre début et fin de dessin)

    // Coordonnées en DIP, relatives au coin de la zone cliente (qui inclut la barre de titre)
    void mouseMove(float x, float y);
    void mouseLeave();
    void mouseDown(float x, float y);
    void wheel(float notches);          // + vers le haut
    void key(int key, bool ctrl, bool shift);   // codes : ui::key, lettres 'A'…'Z'
    void character(wchar_t c);          // saisie de texte (pseudo, adresse du serveur)
    void timer(int id);                 // minuterie demandée par Host::setTimer
    void altMenu(int index);            // F10 ou Alt seul : ouvre le menu 0..3
    bool altKey(wchar_t letter);        // Alt+lettre : menu correspondant dans la langue courante

    // Mode mini (« incrustation ») : seulement l'échiquier sous une fine barre, au premier plan.
    // Menu Affichage ou Ctrl+M ; l'hôte applique la taille et le premier plan (Host::setMiniMode).
    bool miniMode() const;
    void toggleMini();

    CaptionHit captionHit(float x, float y) const;
    void setCaptionHover(CaptionHit h);
    void setCaptionPressed(CaptionHit h);
    bool handCursor() const;            // main au-dessus d'une case jouable
    void systemThemeChanged();

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

}  // namespace ui
