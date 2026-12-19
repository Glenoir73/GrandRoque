// SPDX-License-Identifier: GPL-3.0-or-later
// test_http_reponse.cpp — La lecture d'une reponse HTTP, sur des reponses d'Apache reelles.
//
// Ce test est ne d'un defaut de production. Le transport du bot prenait « tout ce qui suit les
// en-tetes » comme corps. Contre `php -S`, qui annonce toujours un Content-Length et n'emet
// jamais de blocs, c'etait juste ; contre l'Apache du serveur, qui passe en blocs des qu'il ne
// connait pas la longueur a l'avance, le bot recevait du JSON entrecoupe de tailles
// hexadecimales. Il le signalait par « coup refuse », message par defaut emis quand la reponse
// n'a pas de cle 'error' — autrement dit quand elle ne s'analyse pas. Le defaut a vecu des
// semaines, invisible, parce que le banc d'essai ne reproduisait pas le serveur.
//
// D'ou la regle que ce fichier applique : les reponses testees ici sont copiees de ce
// qu'Apache envoie VRAIMENT, en-tetes compris, et non de ce qu'on imagine qu'il envoie.
#include "../net/http_reponse.h"

#include <cstdio>
#include <string>

static int echecs = 0;

static void verifier(bool condition, const char* quoi) {
    std::printf("  %-4s %s\n", condition ? "ok" : "ECHEC", quoi);
    if (!condition) ++echecs;
}

static void attendre(const char* quoi, const std::string& brut, bool flotFerme,
                     int codeAttendu, http::EtatCorps etatAttendu,
                     const std::string& corpsAttendu) {
    http::EnTetes e;
    std::string corps;
    if (!http::analyserEnTetes(brut, e)) {
        verifier(etatAttendu == http::EtatCorps::Incomplet, quoi);
        return;
    }
    const http::EtatCorps etat = http::extraireCorps(brut, e, flotFerme, corps);
    const bool ok = (e.codeHttp == codeAttendu) && (etat == etatAttendu) && (corps == corpsAttendu);
    verifier(ok, quoi);
    if (!ok)
        std::printf("       attendu code=%d etat=%d corps=[%s]\n"
                    "       obtenu  code=%d etat=%d corps=[%s]  (len=%lld blocs=%d)\n",
                    codeAttendu, (int)etatAttendu, corpsAttendu.c_str(),
                    e.codeHttp, (int)etat, corps.c_str(),
                    e.contentLength, (int)e.parBlocs);
}

// Les en-tetes exacts du serveur de production, releves dans la trace du client.
static const char* APACHE =
    "HTTP/1.1 200 OK\r\n"
    "Date: Fri, 06 Nov 2026 08:47:14 GMT\r\n"
    "Server: Apache/2.4.66 (Ubuntu)\r\n"
    "Upgrade: h2,h2c\r\n"
    "Connection: Upgrade, close\r\n";

static const std::string JSON =
    R"({"status":"playing","game_id":61,"online_players":[],"incoming_challenges":[]})";

int main() {
    std::printf("\n== LECTURE D'UNE REPONSE HTTP ==\n");
    using E = http::EtatCorps;

    // 1. Le cas qui marchait deja : Content-Length annonce.
    attendre("Apache avec Content-Length",
             APACHE + std::string("Content-Length: 78\r\n"
                                  "Content-Type: application/json; charset=utf-8\r\n\r\n") + JSON,
             true, 200, E::Complet, JSON);

    // 2. LE CAS QUI CASSAIT LE BOT : Apache en blocs, sans Content-Length.
    attendre("Apache en blocs (le defaut de production)",
             APACHE + std::string("Transfer-Encoding: chunked\r\n"
                                  "Content-Type: application/json; charset=utf-8\r\n\r\n"
                                  "4e\r\n") + JSON + "\r\n0\r\n\r\n",
             true, 200, E::Complet, JSON);

    // 3. Decoupe en PLUSIEURS blocs, ce qu'Apache fait quand PHP vide son tampon en cours de
    //    route. L'ancien code rendait ici « 18{"status... » : du JSON avec des chiffres dedans.
    attendre("plusieurs blocs",
             APACHE + std::string("Transfer-Encoding: chunked\r\n\r\n"
                                  "20\r\n") + JSON.substr(0, 32) + "\r\n" +
             "2e\r\n" + JSON.substr(32) + "\r\n0\r\n\r\n",
             true, 200, E::Complet, JSON);

    // 4. Transfer-Encoding en LISTE : chunked y est le dernier element. Chercher la chaine
    //    « transfer-encoding: chunked » telle quelle rate ce cas.
    attendre("Transfer-Encoding: gzip, chunked",
             APACHE + std::string("Transfer-Encoding: gzip, chunked\r\n\r\n"
                                  "4e\r\n") + JSON + "\r\n0\r\n\r\n",
             true, 200, E::Complet, JSON);

    // 5. Les deux en-tetes presents : les blocs l'emportent (RFC 9112, 6.1).
    attendre("blocs ET Content-Length : blocs gagnent",
             APACHE + std::string("Content-Length: 999\r\n"
                                  "Transfer-Encoding: chunked\r\n\r\n"
                                  "4e\r\n") + JSON + "\r\n0\r\n\r\n",
             true, 200, E::Complet, JSON);

    // 6. Casse inhabituelle des noms d'en-tetes : la RFC l'autorise.
    attendre("en-tetes en casse melangee",
             APACHE + std::string("CONTENT-LENGTH:  78\r\n\r\n") + JSON,
             true, 200, E::Complet, JSON);

    // 7. Ni longueur ni blocs : le corps va jusqu'a la fermeture.
    attendre("sans longueur, flot ferme",
             APACHE + std::string("\r\n") + JSON, true, 200, E::Complet, JSON);
    attendre("sans longueur, flot OUVERT -> incomplet",
             APACHE + std::string("\r\n") + JSON, false, 200, E::Incomplet, JSON);

    // 8. Lectures partielles : il faut demander plus, pas rendre un corps tronque.
    attendre("Content-Length pas encore atteint",
             APACHE + std::string("Content-Length: 78\r\n\r\n") + JSON.substr(0, 40),
             false, 200, E::Incomplet, JSON.substr(0, 40));
    attendre("bloc terminal pas encore arrive",
             APACHE + std::string("Transfer-Encoding: chunked\r\n\r\n4e\r\n") + JSON,
             false, 200, E::Incomplet, JSON);

    // 9. En-tetes incomplets.
    attendre("en-tetes sans ligne vide",
             "HTTP/1.1 200 OK\r\nServer: Apache\r\n", false, 0, E::Incomplet, "");

    // 10. Codes sans corps.
    verifier(http::sansCorps(204) && http::sansCorps(304) && !http::sansCorps(200),
             "204 et 304 n'ont pas de corps, 200 si");

    // 11. Les autres codes sont rendus tels quels : c'est a l'appelant de decider.
    attendre("500 avec un corps d'erreur",
             std::string("HTTP/1.1 500 Internal Server Error\r\nContent-Length: 29\r\n\r\n")
                 + R"({"error":"db_locked"} padding)",
             true, 500, E::Complet, R"({"error":"db_locked"} padding)");

    attendre("302 vers HTTPS",
             "HTTP/1.1 302 Found\r\nLocation: https://x/\r\nContent-Length: 0\r\n\r\n",
             true, 302, E::Complet, "");

    std::printf("\n%s (%d echec(s))\n",
                echecs == 0 ? "LECTURE HTTP : OK" : "LECTURE HTTP : ECHEC", echecs);
    return echecs == 0 ? 0 : 1;
}
