// SPDX-License-Identifier: GPL-3.0-or-later
// http_bot.h — Transport HTTP du bot, pour un reseau LOCAL de confiance.
//
// POURQUOI UN TROISIEME TRANSPORT, ET PAS CELUI DES TESTS
// core/tests/http_sockets.cpp fait presque la meme chose, mais il est ecrit pour un banc
// d'essai : aucun delai de garde, donc un backend qui cesse de repondre figerait le bot pour
// toujours. Celui-ci ajoute ce qui manque pour un service qui doit tourner des mois sans
// surveillance, et rien de plus.
//
// CE QU'IL NE FAIT PAS, VOLONTAIREMENT
// Ni HTTPS, ni redirections, ni keep-alive, ni encodage par blocs. Le bot tourne sur la VM
// qui heberge api.php et s'adresse au backend en clair : il n'y a ni TLS a etablir, ni 301
// vers HTTPS a suivre, puisque la redirection est le fait du vhost public. Lui demander de
// parler a un serveur distant serait un contresens — il n'y a pas de chiffrement ici.
#pragma once
#include "../core/net/online.h"
#include "../core/net/http_reponse.h"
#include <string>

namespace bot {

class TransportLocal : public online::Transport {
public:
    // 'delaiMs' borne l'attente a l'etablissement de la connexion ET a chaque lecture.
    //
    // 'hote' remplace, s'il est fourni, l'en-tete Host deduit de l'URL. C'est ce qui permet
    // de se CONNECTER en 127.0.0.1 tout en designant le bon vhost : Apache choisit le vhost
    // d'apres cet en-tete, et viser l'adresse de boucle sans le preciser tomberait sur le
    // vhost par defaut de la machine, qui n'est pas forcement celui du jeu.
    explicit TransportLocal(int delaiMs = 10000, std::string hote = {})
        : m_delaiMs(delaiMs), m_hote(std::move(hote)) {}
    online::Reponse poster(const std::string& url, const std::string& parametres) override;

private:
    int         m_delaiMs;
    std::string m_hote;
};

} // namespace bot
