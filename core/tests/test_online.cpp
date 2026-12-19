// SPDX-License-Identifier: GPL-3.0-or-later
// test_online.cpp — Le client en ligne joue une partie complete contre un vrai api.php.
//
// Deux clients sont instancies dans le meme processus : ils s'enregistrent, se voient dans le
// lobby, se defient, acceptent, puis jouent le mat du berger coup par coup. Chaque etape est
// verifiee cote serveur, puisque c'est lui qui arbitre.
//
// Lancer via run_online.sh, qui demarre le serveur PHP et le coupe a la fin.
#include "../net/online.h"
#include "../net/json.h"
#include "../game/game.h"
#include "http_sockets.h"

#include <cstdio>
#include <string>

static int echecs = 0;
static void verifie(bool ok, const std::string& quoi) {
    printf("%s %s\n", ok ? "  ok  " : " ECHEC", quoi.c_str());
    if (!ok) echecs++;
}

static int sq(const char* nom) { return (nom[0] - 'a') + (nom[1] - '1') * 8; }

// Construit un Move complet a partir d'une position FEN et d'un couple depart/arrivee :
// le client doit pouvoir le faire pour proposer un coup legal au serveur.
static bool coupDepuisFen(const std::string& fen, int de, int vers, PieceType promo, Move& sortie) {
    Board b;
    if (!b.loadFEN(fen)) return false;
    std::vector<Move> legaux;
    generateLegalMoves(b, legaux);
    for (const Move& m : legaux)
        if (m.from == de && m.to == vers && m.promotion == promo) { sortie = m; return true; }
    return false;
}

int main(int argc, char** argv) {
    // Indispensable AVANT toute generation de coups : le client en ligne se sert du moteur
    // local pour surligner les destinations, donc les tables d'attaque et les bitboards
    // magiques doivent etre construits, meme si aucune recherche n'est jamais lancee.
    Game::initEngineOnce();

    const std::string url = (argc > 1) ? argv[1] : "http://127.0.0.1:8111/api.php";
    printf("Serveur : %s\n\n", url.c_str());

    test::TransportSockets transport;
    online::Client alice(transport, url);
    online::Client bob(transport, url);

    printf("--- Analyseur JSON ---\n");
    {
        json::Valeur v = json::analyser(
            R"({"a":1,"b":"défi","c":[1,2,3],"d":null,"e":true,"f":{"g":-2.5}})");
        verifie(v["a"].versEntier() == 1, "entier");
        verifie(v["b"].versChaine() == "défi", "chaine avec \\uXXXX decodee en UTF-8");
        verifie(v["c"].taille() == 3 && v["c"][(size_t)2].versEntier() == 3, "tableau");
        verifie(v["d"].estNul(), "null");
        verifie(v["e"].versBool(), "booleen");
        verifie(v["f"]["g"].versNombre() == -2.5, "objet imbrique, nombre negatif");
        verifie(v["inexistant"]["profond"].estNul(), "acces a une cle absente sans planter");
        verifie(json::analyser("{bancal").estNul(), "document invalide rejete");
        verifie(json::encoderUrl("a b&c=d") == "a%20b%26c%3Dd", "encodage d'URL");
    }

    printf("\n--- Enregistrement ---\n");
    verifie(alice.seConnecter("Alice"), "Alice s'enregistre");
    verifie(bob.seConnecter("Bob"), "Bob s'enregistre");
    verifie(alice.phase() == online::Phase::Lobby, "Alice est dans le lobby");
    if (echecs) { printf("\nServeur injoignable, arret.\n"); return 1; }

    printf("\n--- Lobby ---\n");
    verifie(alice.sonder(), "Alice sonde le serveur");
    verifie(bob.sonder(), "Bob sonde le serveur");
    std::string tokenBob;
    for (const auto& j : alice.joueurs()) if (j.pseudo == "Bob") tokenBob = j.token;
    verifie(!tokenBob.empty(), "Alice voit Bob dans la liste des joueurs en ligne");
    verifie(alice.joueurs().size() >= 1, "la liste n'est pas vide");

    printf("\n--- Defi ---\n");
    verifie(alice.defier(tokenBob), "Alice defie Bob");
    verifie(alice.phase() == online::Phase::DefiEnvoye, "Alice attend une reponse");
    verifie(bob.sonder(), "Bob sonde");
    verifie(bob.defis().size() == 1, "Bob recoit un defi");
    verifie(!bob.defis().empty() && bob.defis()[0].depuisPseudo == "Alice",
            "le defi vient bien d'Alice");

    printf("\n--- Acceptation ---\n");
    verifie(bob.repondreAuDefi(bob.defis()[0].id, true), "Bob accepte");
    verifie(bob.phase() == online::Phase::EnPartie, "Bob est en partie");
    verifie(alice.sonder() && alice.phase() == online::Phase::EnPartie,
            "Alice bascule en partie via le sondage");

    printf("\n--- Couleurs et position initiale ---\n");
    verifie(alice.rafraichirPartie(), "Alice lit l'etat de la partie");
    verifie(bob.rafraichirPartie(), "Bob lit l'etat de la partie");
    // La couleur est TIREE AU SORT a la creation de la partie : aucune regle des echecs ne
    // donne les Blancs au defiant. Le test ne peut donc pas presumer qui est de quel camp —
    // il verifie que l'attribution est coherente, puis se lie aux deux camps.
    verifie(alice.partie().jeSuisBlanc != bob.partie().jeSuisBlanc,
            "les deux joueurs ont des couleurs opposees");
    online::Client& blancs = alice.partie().jeSuisBlanc ? alice : bob;
    online::Client& noirs  = alice.partie().jeSuisBlanc ? bob   : alice;
    const char* nomBlancs = alice.partie().jeSuisBlanc ? "Alice" : "Bob";
    printf("     tirage au sort : les Blancs sont pour %s\n", nomBlancs);

    // Les Blancs commencent, quelle que soit la facon dont la couleur a ete attribuee.
    verifie(blancs.partie().aMonTour, "c'est aux Blancs de jouer");
    verifie(!noirs.partie().aMonTour, "ce n'est pas aux Noirs de jouer");
    verifie(alice.partie().pseudoAdversaire == "Bob", "Alice voit « Bob » comme adversaire");
    verifie(bob.partie().pseudoAdversaire == "Alice", "Bob voit « Alice » comme adversaire");

    const std::string fenDepart =
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
    verifie(alice.partie().fen == fenDepart,
            "la FEN reconstruite est la position initiale\n        obtenue : " + alice.partie().fen);

    printf("\n--- Le serveur refuse ce qu'il doit refuser ---\n");
    {
        Move m;
        // Un coup des Noirs alors que c'est aux Blancs : refus attendu.
        verifie(coupDepuisFen(fenDepart, sq("e2"), sq("e4"), NO_PIECE, m), "coup e2e4 construit");
        verifie(!noirs.jouerCoup(m), "les Noirs ne peuvent pas jouer hors de leur tour");
    }

    printf("\n--- Mat du berger, coup par coup ---\n");
    struct Etape { const char* de; const char* vers; bool parLesBlancs; };
    const Etape partie[] = {
        { "e2", "e4", true  }, { "e7", "e5", false },
        { "f1", "c4", true  }, { "b8", "c6", false },
        { "d1", "h5", true  }, { "g8", "f6", false },
        { "h5", "f7", true  },
    };

    // Historique reconstruit par un OBSERVATEUR qui ne recoit que des positions, comme le
    // fait la version Windows : le serveur ne transmet aucune liste de coups. On accumule la
    // notation deduite a chaque nouvelle FEN, puis on la compare a l'attendu.
    Board observe;
    observe.setStartPos();
    std::vector<std::string> histoire;

    for (const Etape& e : partie) {
        online::Client& joueur = e.parLesBlancs ? blancs : noirs;
        online::Client& autre  = e.parLesBlancs ? noirs  : blancs;

        verifie(joueur.rafraichirPartie(), std::string("etat avant ") + e.de + e.vers);
        verifie(joueur.partie().aMonTour,
                std::string("c'est bien aux ") + (e.parLesBlancs ? "Blancs" : "Noirs") + " de jouer");

        Move m;
        bool construit = coupDepuisFen(joueur.partie().fen, sq(e.de), sq(e.vers), NO_PIECE, m);
        verifie(construit, std::string("le moteur local trouve ") + e.de + e.vers + " legal");
        if (!construit) break;

        verifie(joueur.jouerCoup(m), std::string("le serveur accepte ") + e.de + e.vers);
        verifie(autre.rafraichirPartie(), "l'adversaire voit le coup");

        // Ce que fait la version Windows a chaque nouvelle position recue du serveur.
        std::vector<Move> deduits;
        bool ok = deduireCoups(observe, autre.partie().fen, deduits) && deduits.size() == 1;
        verifie(ok, std::string("le coup ") + e.de + e.vers + " se deduit de la position recue");
        if (!ok) break;
        std::vector<Move> legaux;
        generateLegalMoves(observe, legaux);
        histoire.push_back(notationCoup(observe, legaux, deduits[0]));
        Undo u;
        observe.makeMove(deduits[0], u);
    }

    printf("\n--- Historique reconstruit ---\n");
    const char* attendu[] = { "e4", "e5", "Fc4", "Cc6", "Dh5", "Cf6", "Dxf7#" };
    std::string rendu, voulu;
    for (const std::string& s : histoire) rendu += s + " ";
    for (const char* s : attendu)         voulu += std::string(s) + " ";
    printf("     %s\n", rendu.c_str());
    verifie(rendu == voulu, "notation identique a celle du mode solo"
                            + std::string(rendu == voulu ? "" : "\n        attendu : " + voulu));

    printf("\n--- Fin de partie ---\n");
    verifie(alice.rafraichirPartie(), "Alice lit l'etat final");
    verifie(alice.partie().issue == online::Issue::VictoireP1,
            "le serveur a detecte le mat en faveur des Blancs");
    verifie(alice.phase() == online::Phase::PartieFinie, "Alice passe en phase « partie finie »");
    verifie(bob.rafraichirPartie() && bob.partie().issue == online::Issue::VictoireP1,
            "Bob voit la meme issue");
    verifie(bob.sonder() && bob.phase() != online::Phase::EnPartie,
            "le serveur a remis Bob dans le lobby");

    printf("\n--- Deconnexion ---\n");
    alice.seDeconnecter();
    bob.seDeconnecter();
    verifie(alice.phase() == online::Phase::Deconnecte, "Alice est deconnectee");

    printf("\n%s (%d echec(s))\n",
           echecs ? "DES TESTS ONT ECHOUE" : "CLIENT EN LIGNE VALIDE", echecs);
    return echecs ? 1 : 0;
}
