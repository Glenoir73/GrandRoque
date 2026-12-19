// SPDX-License-Identifier: GPL-3.0-or-later
// test_chunked.cpp — Le decodage par blocs, partage par le transport Qt et le bot.
//
// Voir le commentaire de tete de linux/src/chunked.h : cette partie du transport est la seule
// qui soit testable sans socket et sans serveur, et c'est aussi celle ou une erreur passe
// inapercue, puisqu'elle rend un JSON tronque plutot qu'une erreur.
#include "../net/chunked.h"

#include <cstdio>
#include <string>

static int echecs = 0;

static void verifier(bool condition, const char* quoi) {
    std::printf("  %-4s %s\n", condition ? "ok" : "ECHEC", quoi);
    if (!condition) ++echecs;
}

static void attendre(const std::string& brut, http::ResultatBlocs resultatAttendu,
                     const std::string& corpsAttendu, const char* quoi) {
    std::string corps;
    const http::ResultatBlocs r = http::decoderBlocs(brut, corps);
    const bool ok = (r == resultatAttendu) && (corps == corpsAttendu);
    verifier(ok, quoi);
    if (!ok) std::printf("       attendu [%s] etat %d, obtenu [%s] etat %d\n",
                         corpsAttendu.c_str(), (int)resultatAttendu,
                         corps.c_str(), (int)r);
}

int main() {
    std::printf("\n== DECODAGE PAR BLOCS (transport Qt) ==\n");

    using R = http::ResultatBlocs;

    attendre("4\r\nabcd\r\n0\r\n\r\n", R::Complet, "abcd",
             "un seul bloc");

    attendre("4\r\nabcd\r\n3\r\nefg\r\n0\r\n\r\n", R::Complet, "abcdefg",
             "deux blocs concatenes");

    // Le cas qui motive le test : la reponse reelle d'api.php, decoupee.
    attendre("18\r\n{\"success\":true,\"fen\":\"8\r\n"     // 0x18 = 24 octets
             "10\r\n/8/8/8/8/8/8/8\"}\r\n"              // 0x10 = 16 octets
             "0\r\n\r\n",
             R::Complet, "{\"success\":true,\"fen\":\"8/8/8/8/8/8/8/8\"}",
             "du JSON coupe au milieu d'une chaine");

    // Taille en hexadecimal majuscule : la RFC l'autorise.
    attendre("A\r\n0123456789\r\n0\r\n\r\n", R::Complet, "0123456789",
             "taille en hexadecimal majuscule");

    // Extensions de bloc : le defaut que le test a mis au jour. Avant correction, la
    // conversion echouait et le corps etait rendu VIDE, avec un succes annonce.
    attendre("4;nom=valeur\r\nabcd\r\n0\r\n\r\n", R::Complet, "abcd",
             "extension de bloc ignoree");

    // Espaces autour de la taille : vus chez certains proxys.
    attendre("4 \r\nabcd\r\n0\r\n\r\n", R::Complet, "abcd",
             "espace apres la taille");

    // Flux interrompu : il faut le DIRE, pas rendre un corps partiel en annoncant un succes.
    // C'est le second defaut corrige : l'ancien code rendait true dans ce cas.
    attendre("4\r\nab", R::Incomplet, "ab",
             "flux coupe au milieu d'un bloc");

    attendre("4\r\nabcd", R::Incomplet, "abcd",
             "CRLF final du bloc manquant");

    // Un bloc entier, mais la ligne de taille du suivant n'est pas encore arrivee. Le corps
    // deja decode est conserve — l'appelant doit pouvoir continuer a lire sans le reperdre —
    // mais l'etat reste Incomplet : il ne faut surtout pas annoncer un corps entier.
    attendre("4\r\nabcd\r\n", R::Incomplet, "abcd",
             "bloc complet mais ligne de taille suivante absente");

    attendre("", R::Incomplet, "",
             "flux vide");

    // Taille illisible : c'est une erreur de transport, pas un corps vide.
    attendre("zz\r\nabcd\r\n0\r\n\r\n", R::Malforme, "",
             "taille non hexadecimale signalee");

    attendre("\r\nabcd\r\n", R::Malforme, "",
             "ligne de taille vide signalee");

    // Taille absurde : ne pas tenter d'allouer.
    attendre("FFFFFFFF\r\nabcd\r\n", R::Malforme, "",
             "taille demesuree refusee");

    // Un corps vide legitime : api.php peut repondre juste "{}" ou rien.
    attendre("0\r\n\r\n", R::Complet, "",
             "corps vide, reponse complete");

    std::printf("\n%s (%d echec(s))\n",
                echecs == 0 ? "DECODAGE PAR BLOCS : OK" : "DECODAGE PAR BLOCS : ECHEC", echecs);
    return echecs == 0 ? 0 : 1;
}
