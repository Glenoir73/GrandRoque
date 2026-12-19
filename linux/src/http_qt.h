// SPDX-License-Identifier: GPL-3.0-or-later
// http_qt.h — Transport HTTP(S) du jeu en ligne, pour la version Qt.
//
// Pendant de windows/src/http_winhttp.h. L'interface online::Transport est volontairement
// minuscule — une requete, une reponse — precisement pour que chaque plateforme l'implemente
// avec ce qu'elle a : WinHTTP sous Windows, Qt ici, Kotlin sous Android, des sockets pour le
// bot. Le protocole, lui, ne sait pas ou il tourne.
//
// BLOQUANT, ET C'EST VOULU. Reseau l'appelle depuis son propre fil, jamais depuis le fil
// graphique. QNetworkAccessManager, asynchrone et lie a une boucle d'evenements, aurait
// impose une gymnastique inutile ici : QSslSocket avec ses attentes explicites correspond
// exactement au contrat demande.
#pragma once

#include "../../core/net/online.h"

#include <QByteArray>
#include <QString>
#include <string>

class TransportQt : public online::Transport {
public:
    explicit TransportQt(int delaiMs = 10000) : m_delaiMs(delaiMs) {}
    online::Reponse poster(const std::string& url, const std::string& parametres) override;

private:
    int m_delaiMs;
};
