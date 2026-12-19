// SPDX-License-Identifier: GPL-3.0-or-later
// test_humain.cpp — Joue le role de l'adversaire humain, pour valider le bot de bout en bout.
//
// Lance par test_bot.sh, qui demarre un vrai api.php et un vrai bot. Ce programme s'enregistre
// comme un joueur ordinaire, attend de voir le bot dans le lobby, le defie, puis joue une
// dizaine de demi-coups en verifiant qu'il repond a chaque fois. Rien n'est simule : les deux
// cotes parlent au meme serveur, qui arbitre.
#include "../core/tests/http_sockets.h"
#include "../core/game/game.h"
#include "../core/game/langue.h"
#include "../core/net/online.h"

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

static int echecs = 0;
static void verifie(bool ok, const std::string& quoi) {
    std::printf("%s %s\n", ok ? "  ok  " : " ECHEC", quoi.c_str());
    if (!ok) echecs++;
}

static void dormir(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

// Attend qu'une condition devienne vraie, en sondant. Rend false au bout du delai.
template <typename F>
static bool attendre(online::Client& c, int delaiMaxMs, F condition) {
    for (int ecoule = 0; ecoule < delaiMaxMs; ecoule += 300) {
        c.sonder();
        if (condition()) return true;
        dormir(300);
    }
    return false;
}

int main(int argc, char** argv) {
    if (argc < 3) { std::printf("usage : %s <url> <pseudo-du-bot>\n", argv[0]); return 2; }
    const std::string url = argv[1];
    const std::string pseudoBot = argv[2];

    Game::initEngineOnce();
    definirLangue(Langue::FR);

    test::TransportSockets transport;
    online::Client humain(transport, url);

    std::printf("--- Enregistrement ---\n");
    verifie(humain.seConnecter("Humain"), "le joueur humain s'enregistre");

    std::printf("\n--- Le bot est-il visible dans le lobby ? ---\n");
    std::string tokenBot;
    bool vu = attendre(humain, 20000, [&] {
        for (const online::JoueurEnLigne& j : humain.joueurs())
            if (j.pseudo == pseudoBot) { tokenBot = j.token; return true; }
        return false;
    });
    verifie(vu, "le bot « " + pseudoBot + " » apparait dans la liste des joueurs");
    if (!vu) { std::printf("\nDES TESTS ONT ECHOUE (%d)\n", echecs + 1); return 1; }

    std::printf("\n--- Defi ---\n");
    verifie(humain.defier(tokenBot), "le defi part vers le bot");
    // Personne n'accepte a notre place : si le bot n'accepte pas de lui-meme, rien n'arrive.
    bool accepte = attendre(humain, 20000,
                            [&] { return humain.phase() == online::Phase::EnPartie; });
    verifie(accepte, "le bot accepte le defi tout seul");
    if (!accepte) { std::printf("\nDES TESTS ONT ECHOUE (%d)\n", echecs + 1); return 1; }

    verifie(humain.rafraichirPartie(), "l'etat de la partie est lisible");
    std::printf("     nous jouons les %s, contre « %s »\n",
                humain.partie().jeSuisBlanc ? "Blancs" : "Noirs",
                humain.partie().pseudoAdversaire.c_str());

    std::printf("\n--- Partie : le bot doit repondre a chaque coup ---\n");
    const int COUPS_A_JOUER = 5;
    int joues = 0, reponses = 0;
    bool partieFinie = false;

    for (int tour = 0; tour < COUPS_A_JOUER && !partieFinie; tour++) {
        // Attendre notre tour : au premier tour, c'est le bot qui ouvre s'il a les Blancs.
        bool aNous = false;
        for (int ecoule = 0; ecoule < 30000; ecoule += 300) {
            if (!humain.rafraichirPartie()) break;
            if (humain.partie().issue != online::Issue::Aucune) { partieFinie = true; break; }
            if (humain.partie().aMonTour) { aNous = true; break; }
            dormir(300);
        }
        if (partieFinie) break;
        if (!aNous) { verifie(false, "le bot n'a pas rendu la main dans les 30 s"); break; }
        if (tour == 0 && !humain.partie().jeSuisBlanc) reponses++;   // le bot a ouvert

        Board plateau;
        if (!plateau.loadFEN(humain.partie().fen)) { verifie(false, "position illisible"); break; }
        std::string fenAvant = humain.partie().fen;

        Move coup = choisirCoupMoteur(plateau, {}, Level::Debutant);
        std::vector<Move> legaux;
        generateLegalMoves(plateau, legaux);
        std::string notation = notationCoup(plateau, legaux, coup);

        if (!humain.jouerCoup(coup)) {
            verifie(false, "le serveur refuse notre coup " + notation + " : " + humain.derniereErreur());
            break;
        }
        joues++;
        std::printf("     nous jouons %s\n", notation.c_str());

        // Le bot doit repondre : la position doit changer et la main nous revenir.
        bool repondu = false;
        for (int ecoule = 0; ecoule < 30000; ecoule += 300) {
            if (!humain.rafraichirPartie()) break;
            if (humain.partie().issue != online::Issue::Aucune) { partieFinie = true; repondu = true; break; }
            if (humain.partie().aMonTour && humain.partie().fen != fenAvant) { repondu = true; break; }
            dormir(300);
        }
        verifie(repondu, "le bot a repondu au coup " + std::to_string(tour + 1));
        if (!repondu) break;
        if (!partieFinie) reponses++;
    }

    std::printf("     %d coups joues, %d reponses du bot\n", joues, reponses);
    verifie(joues >= COUPS_A_JOUER || partieFinie, "la partie a avance normalement");

    std::printf("\n--- Retour au lobby ---\n");
    verifie(humain.quitterLaPartie(), "le joueur humain quitte la partie");
    // Le bot doit s'en apercevoir et redevenir disponible, sans quoi il resterait bloque en
    // « partie finie » et n'accepterait plus jamais de defi.
    bool revenu = attendre(humain, 25000, [&] {
        for (const online::JoueurEnLigne& j : humain.joueurs())
            if (j.pseudo == pseudoBot) return true;
        return false;
    });
    verifie(revenu, "le bot revient dans le lobby et redevient defiable");

    humain.seDeconnecter();
    std::printf("\n%s (%d echec(s))\n",
                echecs ? "DES TESTS ONT ECHOUE" : "LE BOT EST VALIDE", echecs);
    return echecs ? 1 : 0;
}
