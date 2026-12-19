// SPDX-License-Identifier: GPL-3.0-or-later
#include "http_sockets.h"

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cstring>
#include <string>

namespace test {

namespace {

// Decoupe "http://hote:port/chemin" en ses trois morceaux.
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

} // namespace

online::Reponse TransportSockets::poster(const std::string& url, const std::string& parametres) {
    online::Reponse r;
    std::string hote, port, chemin;
    if (!decouperUrl(url, hote, port, chemin)) { r.erreur = "url invalide"; return r; }

    addrinfo indices{};
    indices.ai_family = AF_UNSPEC;
    indices.ai_socktype = SOCK_STREAM;
    addrinfo* resultat = nullptr;
    if (getaddrinfo(hote.c_str(), port.c_str(), &indices, &resultat) != 0) {
        r.erreur = "hote introuvable"; return r;
    }

    int fd = -1;
    for (addrinfo* a = resultat; a; a = a->ai_next) {
        fd = ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        if (::connect(fd, a->ai_addr, a->ai_addrlen) == 0) break;
        ::close(fd); fd = -1;
    }
    freeaddrinfo(resultat);
    if (fd < 0) { r.erreur = "connexion refusee"; return r; }

    std::string requete =
        "POST " + chemin + " HTTP/1.1\r\n"
        "Host: " + hote + ":" + port + "\r\n"
        "Content-Type: application/x-www-form-urlencoded\r\n"
        "Content-Length: " + std::to_string(parametres.size()) + "\r\n"
        "Connection: close\r\n\r\n" + parametres;

    size_t envoye = 0;
    while (envoye < requete.size()) {
        ssize_t n = ::send(fd, requete.data() + envoye, requete.size() - envoye, 0);
        if (n <= 0) { ::close(fd); r.erreur = "envoi interrompu"; return r; }
        envoye += (size_t)n;
    }

    std::string brut;
    char tampon[4096];
    ssize_t n;
    while ((n = ::recv(fd, tampon, sizeof(tampon), 0)) > 0) brut.append(tampon, (size_t)n);
    ::close(fd);
    if (brut.empty()) { r.erreur = "reponse vide"; return r; }

    // La MEME interpretation que le bot et que la version Qt : core/net/http_reponse.h.
    // Ce transport prenait, lui aussi, « tout ce qui suit les en-tetes » comme corps. Contre
    // `php -S`, qui annonce toujours un Content-Length, cela ne se voyait pas — et c'est
    // precisement pourquoi le defaut equivalent dans le bot a survecu si longtemps : le banc
    // d'essai partageait l'erreur du code teste.
    http::EnTetes entetes;
    if (!http::analyserEnTetes(brut, entetes)) { r.erreur = "reponse malformee"; return r; }
    r.codeHttp = entetes.codeHttp;

    if (http::sansCorps(r.codeHttp)) { r.ok = true; return r; }
    switch (http::extraireCorps(brut, entetes, true, r.corps)) {
        case http::EtatCorps::Complet:   r.ok = true;                                  return r;
        case http::EtatCorps::Incomplet: r.erreur = "reponse incomplete";  r.corps.clear(); return r;
        case http::EtatCorps::Malforme:  r.erreur = "blocs illisibles";    r.corps.clear(); return r;
    }
    r.erreur = "reponse illisible";
    return r;
}

} // namespace test
