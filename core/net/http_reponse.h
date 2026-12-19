// SPDX-License-Identifier: GPL-3.0-or-later
// http_reponse.h — Lecture d'une reponse HTTP/1.1 : ligne de statut, en-tetes, corps.
//
// POURQUOI CE FICHIER EXISTE
// Chaque plateforme apporte son propre moyen de LIRE des octets — WinHTTP, QSslSocket, des
// sockets POSIX, HttpURLConnection — mais l'interpretation de ces octets est la meme partout.
// Elle etait pourtant ecrite trois fois, et une des trois copies etait fausse : le transport
// du bot prenait « tout ce qui suit les en-tetes » comme corps, sans regarder Content-Length
// ni Transfer-Encoding. Contre `php -S`, qui annonce toujours une longueur et n'emet jamais
// de blocs, cela marchait ; contre Apache, qui passe en blocs des qu'il ne connait pas la
// longueur a l'avance, le bot recevait du JSON entrecoupe de tailles hexadecimales et le
// signalait par un « coup refuse » trompeur. Le journal du serveur l'a montre apres des
// semaines de fonctionnement apparemment normal.
//
// Les fonctions ci-dessous sont PURES : des octets en entree, un code et un corps en sortie.
// Elles se testent donc sans reseau, avec des reponses d'Apache reelles — core/tests/run.sh.
#pragma once

#include "chunked.h"

#include <cstddef>
#include <string>

namespace http {

struct EnTetes {
    int         codeHttp = 0;
    long long   contentLength = -1;   // -1 : absent
    bool        parBlocs = false;     // Transfer-Encoding: chunked
    std::size_t debutCorps = 0;       // index du premier octet du corps dans le brut
};

// Trouve la fin des en-tetes et les interprete. Rend false si « \r\n\r\n » n'est pas encore
// arrive : l'appelant doit alors lire davantage.
inline bool analyserEnTetes(const std::string& brut, EnTetes& e) {
    const std::size_t fin = brut.find("\r\n\r\n");
    if (fin == std::string::npos) return false;
    e.debutCorps = fin + 4;

    const std::string entetes = brut.substr(0, fin);

    // « HTTP/1.1 200 OK » : le code suit le premier espace.
    const std::size_t espace = entetes.find(' ');
    e.codeHttp = 0;
    if (espace != std::string::npos) {
        for (std::size_t i = espace + 1; i < entetes.size() && entetes[i] >= '0' && entetes[i] <= '9'; i++)
            e.codeHttp = e.codeHttp * 10 + (entetes[i] - '0');
    }

    // Les noms d'en-tetes ne sont pas sensibles a la casse (RFC 9110), et les serveurs en
    // profitent : comparer en minuscules, toujours.
    std::string bas = entetes;
    for (char& c : bas) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');

    e.contentLength = -1;
    const std::size_t posL = bas.find("content-length:");
    if (posL != std::string::npos) {
        std::size_t i = posL + 15;
        while (i < bas.size() && (bas[i] == ' ' || bas[i] == '\t')) i++;
        long long v = 0;
        bool chiffre = false;
        for (; i < bas.size() && bas[i] >= '0' && bas[i] <= '9'; i++) { v = v * 10 + (bas[i] - '0'); chiffre = true; }
        if (chiffre) e.contentLength = v;
    }

    // Le nombre d'espaces apres le deux-points n'est pas garanti, et la valeur peut etre une
    // LISTE (« gzip, chunked »), dont chunked est obligatoirement le dernier element. Chercher
    // la sous-chaine « chunked » dans la valeur de l'en-tete couvre les deux cas ; chercher
    // « transfer-encoding: chunked » tel quel, non — et c'eut ete un defaut silencieux de plus.
    e.parBlocs = false;
    const std::size_t posT = bas.find("transfer-encoding:");
    if (posT != std::string::npos) {
        const std::size_t finLigne = bas.find("\r\n", posT);
        const std::string valeur = bas.substr(posT, (finLigne == std::string::npos ? bas.size() : finLigne) - posT);
        e.parBlocs = valeur.find("chunked") != std::string::npos;
    }
    return true;
}

enum class EtatCorps {
    Complet,      // le corps est entier
    Incomplet,    // il faut lire davantage
    Malforme      // blocs illisibles : la reponse n'est pas exploitable
};

// Extrait le corps de 'brut' selon les en-tetes deja interpretes.
// 'flotFerme' dit si le pair a ferme la connexion : sans Content-Length ni blocs, c'est la
// fermeture — et elle seule — qui marque la fin du corps (RFC 9112, § 6.3).
inline EtatCorps extraireCorps(const std::string& brut, const EnTetes& e,
                               bool flotFerme, std::string& corps) {
    const std::string reste = (e.debutCorps <= brut.size()) ? brut.substr(e.debutCorps) : std::string();

    if (e.parBlocs) {
        // Transfer-Encoding l'emporte sur Content-Length quand les deux sont presents
        // (RFC 9112, § 6.1) : un serveur qui envoie les deux decrit le corps par les blocs.
        switch (decoderBlocs(reste, corps)) {
            case ResultatBlocs::Complet:   return EtatCorps::Complet;
            case ResultatBlocs::Incomplet: return EtatCorps::Incomplet;
            case ResultatBlocs::Malforme:  return EtatCorps::Malforme;
        }
    }

    if (e.contentLength >= 0) {
        if (reste.size() < (std::size_t)e.contentLength) { corps = reste; return EtatCorps::Incomplet; }
        corps = reste.substr(0, (std::size_t)e.contentLength);
        return EtatCorps::Complet;
    }

    // Ni longueur ni blocs : le corps va jusqu'a la fermeture.
    corps = reste;
    return flotFerme ? EtatCorps::Complet : EtatCorps::Incomplet;
}

// 204 et 304 n'ont jamais de corps, et une reponse a HEAD non plus. Le client ne les emet
// pas, mais un intermediaire peut en produire : les traiter comme un corps vide complet
// evite d'attendre indefiniment des octets qui ne viendront pas.
inline bool sansCorps(int codeHttp) {
    return codeHttp == 204 || codeHttp == 304 || (codeHttp >= 100 && codeHttp < 200);
}

} // namespace http
