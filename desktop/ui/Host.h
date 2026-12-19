// SPDX-License-Identifier: GPL-3.0-or-later
// Host.h — Services de la plateforme utilisés par l'interface portable (AppCore)
//
// Fenêtre, minuteries, menus contextuels, presse-papiers, sons, thème du système, réveil du fil
// d'interface depuis les fils de calcul, transport HTTP du jeu en ligne. Réalisé par
// windows/src/WinMain.cpp (Win32) et linux/src/QtMain.cpp (Qt 6).
#pragma once

#include "Gfx.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace online { class Transport; }

namespace ui {

// Codes de touches (mêmes valeurs que les codes virtuels de Windows)
namespace key {
constexpr int Backspace = 0x08, Tab = 0x09, Return = 0x0D, Escape = 0x1B;
constexpr int F1 = 0x70, F2 = 0x71, Comma = 0xBC;   // lettres : 'A'…'Z'
}

struct MenuItem {
    unsigned id = 0;                // 0 : séparateur (si label vide) ou sous-menu
    std::wstring label;             // « & » devant la lettre d'accès, « \t » avant le raccourci
    bool enabled = true, checked = false, radio = false;
    std::vector<MenuItem> sub;      // non vide : sous-menu
    static MenuItem separator() { return {}; }
};

class Host {
public:
    virtual ~Host() = default;

    virtual SizeF clientSize() const = 0;          // en DIP
    virtual void invalidate() = 0;                 // redessiner dès que possible
    virtual void setTimer(int id, int ms) = 0;     // périodique, remplace une minuterie du même id
    virtual void killTimer(int id) = 0;
    // Exécute f sur le fil d'interface (appelable depuis n'importe quel fil)
    virtual void post(std::function<void()> f) = 0;

    // Menu contextuel sous le point (x, y) de la fenêtre (DIP) ; renvoie l'id choisi, 0 sinon
    virtual unsigned popupMenu(const std::vector<MenuItem>& items, float x, float y) = 0;

    virtual std::wstring clipboardText() = 0;
    virtual void setClipboardText(const std::wstring& s) = 0;
    virtual void beep(bool positive) = 0;
    virtual void playSound(const std::vector<uint8_t>& wav) = 0;

    virtual bool systemDarkMode() const = 0;
    virtual void themeChanged(bool dark) = 0;      // barre de titre, menus natifs…
    virtual bool isActive() const = 0;             // fenêtre au premier plan
    virtual bool isMaximized() const = 0;
    virtual void minimize() = 0;
    virtual void toggleMaximize() = 0;
    virtual void close() = 0;
    // Mode mini : vrai = petite fenêtre toujours au premier plan (taille et position mémorisées
    // pour la session), faux = retour à la fenêtre normale telle qu'elle était.
    virtual void setMiniMode(bool on) = 0;

    // Transport HTTP(S) du jeu en ligne : WinHTTP sous Windows, QtNetwork sous Linux.
    // Utilisé depuis le fil réseau (core/net/reseau.h), qui le garde aussi longtemps que lui.
    virtual std::unique_ptr<online::Transport> makeTransport() = 0;
};

// Conversions UTF-8 <-> std::wstring (UTF-16 sous Windows, UTF-32 ailleurs)
std::wstring fromUtf8(const std::string& s);
std::string toUtf8(const std::wstring& w);

}  // namespace ui
