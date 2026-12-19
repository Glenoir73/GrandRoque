// SPDX-License-Identifier: GPL-3.0-or-later
#include "http_bot.h"

#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <cerrno>
#include <cstdlib>
#include <cstring>

namespace bot {
namespace {

// Decoupe "http://hote[:port]/chemin" en ses trois morceaux.
bool decouperUrl(const std::string& url, std::string& hote, std::string& port, std::string& chemin) {
    const std::string prefixe = "http://";
    if (url.compare(0, prefixe.size(), prefixe) != 0) return false;
    size_t debut = prefixe.size();
    size_t slash = url.find('/', debut);
    std::string autorite = (slash == std::string::npos) ? url.substr(debut)
                                                        : url.substr(debut, slash - debut);
    chemin = (slash == std::string::npos) ? "/" : url.substr(slash);
    size_t deuxPoints = autorite.find(':');
    if (deuxPoints == std::string::npos) { hote = autorite; port = "80"; }
    else { hote = autorite.substr(0, deuxPoints); port = autorite.substr(deuxPoints + 1); }
    return !hote.empty();
}

void poserDelais(int fd, int delaiMs) {
    timeval t{};
    t.tv_sec  = delaiMs / 1000;
    t.tv_usec = (delaiMs % 1000) * 1000;
    // Lecture ET ecriture : un backend qui accepte la connexion puis ne lit plus bloquerait
    // tout autant qu'un backend muet.
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof(t));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &t, sizeof(t));
}

} // namespace

online::Reponse TransportLocal::poster(const std::string& url, const std::string& parametres) {
    online::Reponse r;
    std::string hote, port, chemin;
    if (!decouperUrl(url, hote, port, chemin)) {
        r.erreur = "url invalide (http:// attendu)";
        return r;
    }

    addrinfo indices{};
    indices.ai_family = AF_UNSPEC;
    indices.ai_socktype = SOCK_STREAM;
    addrinfo* resultat = nullptr;
    if (getaddrinfo(hote.c_str(), port.c_str(), &indices, &resultat) != 0) {
        r.erreur = "hote introuvable : " + hote;
        return r;
    }

    int fd = -1;
    for (addrinfo* a = resultat; a; a = a->ai_next) {
        fd = ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        poserDelais(fd, m_delaiMs);     // AVANT connect : il faut aussi le borner
        if (::connect(fd, a->ai_addr, a->ai_addrlen) == 0) break;
        ::close(fd);
        fd = -1;
    }
    freeaddrinfo(resultat);
    if (fd < 0) { r.erreur = "connexion impossible vers " + hote + ":" + port; return r; }

    // L'en-tete Host designe le VHOST, et non la machine joignable : les deux se confondent
    // d'ordinaire, mais pas lorsqu'on se connecte en boucle locale pour atteindre un vhost
    // nomme. D'ou la possibilite de le fixer independamment de l'adresse de connexion. Le
    // port y figure quand il n'est pas celui par defaut, comme l'exige HTTP/1.1.
    std::string enTeteHost = !m_hote.empty() ? m_hote
                           : (port == "80" ? hote : hote + ":" + port);
    std::string requete =
        "POST " + chemin + " HTTP/1.1\r\n"
        "Host: " + enTeteHost + "\r\n"
        "User-Agent: echecs-bot\r\n"
        "Content-Type: application/x-www-form-urlencoded\r\n"
        "Content-Length: " + std::to_string(parametres.size()) + "\r\n"
        "Connection: close\r\n\r\n" + parametres;

    size_t envoye = 0;
    while (envoye < requete.size()) {
        ssize_t n = ::send(fd, requete.data() + envoye, requete.size() - envoye, 0);
        if (n <= 0) {
            ::close(fd);
            r.erreur = (errno == EAGAIN || errno == EWOULDBLOCK) ? "delai depasse a l'envoi"
                                                                 : "envoi interrompu";
            return r;
        }
        envoye += (size_t)n;
    }

    std::string brut;
    char tampon[4096];
    for (;;) {
        ssize_t n = ::recv(fd, tampon, sizeof(tampon), 0);
        if (n > 0) { brut.append(tampon, (size_t)n); continue; }
        if (n == 0) break;                                  // fin propre (Connection: close)
        ::close(fd);
        r.erreur = (errno == EAGAIN || errno == EWOULDBLOCK) ? "delai depasse a la lecture"
                                                             : "lecture interrompue";
        return r;
    }
    ::close(fd);

    if (brut.empty()) { r.erreur = "reponse vide"; return r; }

    http::EnTetes entetes;
    if (!http::analyserEnTetes(brut, entetes)) { r.erreur = "reponse malformee"; return r; }
    r.codeHttp = entetes.codeHttp;

    // Une redirection n'est PAS suivie : elle signale qu'on parle au vhost public, lequel
    // renvoie vers HTTPS. Le dire franchement vaut mieux qu'une reponse vide inexplicable.
    if (r.codeHttp >= 300 && r.codeHttp < 400) {
        r.erreur = "le serveur redirige (" + std::to_string(r.codeHttp) +
                   ") : viser le backend en clair, pas le vhost public";
        return r;
    }

    // Le corps est extrait selon Content-Length ou le decoupage en blocs, et non pris pour
    // « tout ce qui suit les en-tetes ».
    //
    // C'EST LA CORRECTION D'UN DEFAUT DE PRODUCTION. L'ancienne version prenait le reste tel
    // quel. Contre `php -S`, qui annonce toujours une longueur, elle etait juste ; contre
    // Apache, qui passe en blocs des qu'il ne connait pas la longueur a l'avance, le bot
    // recevait du JSON entrecoupe de tailles hexadecimales et repondait « coup refuse » ou
    // « reponse au defi refusee » — ses messages par defaut, emis quand la reponse ne
    // s'analyse pas. Le journal du serveur en portait la trace depuis des semaines.
    //
    // 'flotFerme' vaut true : on a lu jusqu'a recv() == 0, puisque la requete porte
    // « Connection: close ».
    if (http::sansCorps(r.codeHttp)) { r.ok = true; return r; }
    switch (http::extraireCorps(brut, entetes, true, r.corps)) {
        case http::EtatCorps::Complet:
            r.ok = true;
            return r;
        case http::EtatCorps::Incomplet:
            r.erreur = "reponse incomplete (" + std::to_string(r.corps.size()) + " octets recus"
                     + (entetes.contentLength >= 0
                            ? ", " + std::to_string(entetes.contentLength) + " annonces)"
                            : ", decoupage en blocs interrompu)");
            r.corps.clear();
            return r;
        case http::EtatCorps::Malforme:
            r.erreur = "decoupage en blocs illisible";
            r.corps.clear();
            return r;
    }
    r.erreur = "reponse illisible";
    return r;
}

} // namespace bot
