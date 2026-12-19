// SPDX-License-Identifier: GPL-3.0-or-later
#include "http_winhttp.h"
// NOMINMAX, WIN32_LEAN_AND_MEAN et la cible Windows 10 avant windows.h
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <winhttp.h>
#include <vector>

#pragma comment(lib, "winhttp.lib")

namespace {

std::wstring versLarge(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring r((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &r[0], n);
    return r;
}

} // namespace

TransportWinHttp::TransportWinHttp() {
    // WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY : suit la configuration de proxy du systeme, y
    // compris les scripts de configuration automatique. Indispensable derriere un proxy
    // d'entreprise ; sans danger ailleurs.
    m_session = WinHttpOpen(L"Echecs/1.0",
                            WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (m_session) {
        // Delais serres : un sondage du lobby qui traine bloquerait le thread reseau et
        // retarderait l'affichage des coups de l'adversaire. 10 s suffisent largement.
        WinHttpSetTimeouts((HINTERNET)m_session, 5000, 5000, 10000, 10000);
    }
}

TransportWinHttp::~TransportWinHttp() {
    if (m_session) WinHttpCloseHandle((HINTERNET)m_session);
}

online::Reponse TransportWinHttp::poster(const std::string& url, const std::string& parametres) {
    online::Reponse reponse;
    if (!m_session) { reponse.erreur = "WinHTTP indisponible"; return reponse; }

    std::wstring urlLarge = versLarge(url);

    // Decoupage de l'URL par WinHTTP plutot qu'a la main : il gere les ports explicites,
    // l'absence de chemin et la difference http/https.
    URL_COMPONENTS morceaux{};
    morceaux.dwStructSize = sizeof(morceaux);
    wchar_t hote[256] = {}, chemin[1024] = {};
    morceaux.lpszHostName = hote;         morceaux.dwHostNameLength = ARRAYSIZE(hote);
    morceaux.lpszUrlPath = chemin;        morceaux.dwUrlPathLength = ARRAYSIZE(chemin);
    if (!WinHttpCrackUrl(urlLarge.c_str(), (DWORD)urlLarge.size(), 0, &morceaux)) {
        reponse.erreur = "adresse du serveur invalide";
        return reponse;
    }

    HINTERNET connexion = WinHttpConnect((HINTERNET)m_session, hote, morceaux.nPort, 0);
    if (!connexion) { reponse.erreur = "connexion impossible"; return reponse; }

    DWORD drapeaux = (morceaux.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET requete = WinHttpOpenRequest(connexion, L"POST", chemin, nullptr,
                                           WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES, drapeaux);
    if (!requete) {
        WinHttpCloseHandle(connexion);
        reponse.erreur = "requete impossible";
        return reponse;
    }

    static const wchar_t* ENTETES =
        L"Content-Type: application/x-www-form-urlencoded\r\n";

    BOOL ok = WinHttpSendRequest(requete, ENTETES, (DWORD)-1,
                                 (LPVOID)parametres.data(), (DWORD)parametres.size(),
                                 (DWORD)parametres.size(), 0);
    if (ok) ok = WinHttpReceiveResponse(requete, nullptr);

    if (!ok) {
        DWORD code = GetLastError();
        // Les trois erreurs que l'utilisateur rencontrera reellement : pas de reseau, serveur
        // injoignable, certificat refuse. Les autres n'apprendraient rien de plus qu'un
        // numero, donc on les regroupe.
        switch (code) {
            case ERROR_WINHTTP_CANNOT_CONNECT:      reponse.erreur = "serveur injoignable"; break;
            case ERROR_WINHTTP_NAME_NOT_RESOLVED:   reponse.erreur = "adresse introuvable"; break;
            case ERROR_WINHTTP_TIMEOUT:             reponse.erreur = "delai depasse"; break;
            case ERROR_WINHTTP_SECURE_FAILURE:      reponse.erreur = "certificat refuse"; break;
            default:                                reponse.erreur = "erreur reseau"; break;
        }
        WinHttpCloseHandle(requete);
        WinHttpCloseHandle(connexion);
        return reponse;
    }

    DWORD statut = 0, taille = sizeof(statut);
    WinHttpQueryHeaders(requete, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &statut, &taille, WINHTTP_NO_HEADER_INDEX);
    reponse.codeHttp = (int)statut;

    // Lecture du corps. api.php renvoie quelques centaines d'octets, mais le plateau complet
    // d'une partie depasse le kilo-octet : on boucle.
    std::string corps;
    for (;;) {
        DWORD disponible = 0;
        if (!WinHttpQueryDataAvailable(requete, &disponible) || disponible == 0) break;
        std::vector<char> tampon(disponible);
        DWORD lus = 0;
        if (!WinHttpReadData(requete, tampon.data(), disponible, &lus) || lus == 0) break;
        corps.append(tampon.data(), lus);
    }

    WinHttpCloseHandle(requete);
    WinHttpCloseHandle(connexion);

    reponse.corps = std::move(corps);
    // ok == true meme sur un 4xx : api.php renvoie ses erreurs applicatives avec un code HTTP
    // d'erreur ET un corps JSON exploitable ({"error":"not_your_turn"}). C'est au client du
    // protocole de les lire, pas au transport de les masquer.
    reponse.ok = true;
    return reponse;
}
