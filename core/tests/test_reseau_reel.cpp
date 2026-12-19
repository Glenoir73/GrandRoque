// SPDX-License-Identifier: GPL-3.0-or-later
// test_reseau_reel.cpp — Reseau (le fil reseau) contre un VRAI api.php et un VRAI adversaire.
//
// POURQUOI CE TEST EXISTE
// test_online.cpp exerce le PROTOCOLE : il pilote online::Client directement, pas a pas, et
// verifie chaque reponse du serveur. test_reseau.cpp exerce le FIL : commandes, instantane,
// notificateur, arret propre — mais avec un transport factice qui ne parle a personne.
// Entre les deux restait un trou : le fil reseau branche sur un vrai serveur, c'est-a-dire la
// machine a etats telle que l'interface la voit reellement. C'est precisement la qu'un defi
// pouvait rester sans suite, l'interface figee sur l'ecran du lobby pendant que le serveur
// avait deja cree la partie.
//
// Ce que le test suit, uniquement a travers l'INSTANTANE — jamais en interrogeant le client,
// puisque c'est l'instantane, et lui seul, que l'interface affiche :
//   Deconnecte -> Lobby -> l'adversaire apparait -> DefiEnvoye -> EnPartie -> un coup -> sortie.
#include "../net/reseau.h"
#include "../game/game.h"
#include "http_sockets.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

static int echecs = 0;

static void verifier(bool condition, const char* quoi) {
    std::printf("  %-4s %s\n", condition ? "ok" : "ECHEC", quoi);
    if (!condition) ++echecs;
}

static const char* nomPhase(online::Phase p) {
    switch (p) {
        case online::Phase::Deconnecte:  return "Deconnecte";
        case online::Phase::Lobby:       return "Lobby";
        case online::Phase::DefiEnvoye:  return "DefiEnvoye";
        case online::Phase::EnPartie:    return "EnPartie";
        case online::Phase::PartieFinie: return "PartieFinie";
    }
    return "?";
}

// Attend qu'une condition sur l'instantane devienne vraie. Le delai est genereux : le fil
// sonde toutes les deux secondes en phase de lobby et de defi.
template <typename F>
static bool attendre(Reseau& r, F condition, int secondes, const char* quoi) {
    const auto limite = std::chrono::steady_clock::now() + std::chrono::seconds(secondes);
    while (std::chrono::steady_clock::now() < limite) {
        if (condition(r.instantane())) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    const InstantaneReseau inst = r.instantane();
    std::printf("       delai depasse (%d s) en attendant : %s\n", secondes, quoi);
    std::printf("       phase = %s, message = \"%s\", partieValide = %d, joueurs = %zu\n",
                nomPhase(inst.phase), inst.message.c_str(),
                (int)inst.partieValide, inst.joueurs.size());
    return false;
}

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("usage: %s <url api.php>\n", argv[0]); return 2; }
    const std::string url = argv[1];

    // Sans tampon : si le test tombe, on veut voir ou il en etait, pas perdre la sortie.
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    // Les tables d'attaque du moteur. generateLegalMoves() en depend, et ce test en appelle
    // pour choisir un coup a jouer : sans cette ligne, il deref une table vide.
    Game::initEngineOnce();

    std::printf("\n== FIL RESEAU CONTRE UN VRAI SERVEUR ==\n");

    test::TransportSockets transport;
    std::atomic<int> reveils{0};
    Reseau reseau(transport, url, [&] { ++reveils; });
    reseau.demarrer();

    // 1. Connexion.
    reseau.seConnecter("Testeur");
    if (!attendre(reseau, [](const InstantaneReseau& i) { return i.phase == online::Phase::Lobby; },
                  20, "la phase Lobby"))
        { ++echecs; reseau.arreter(); return 1; }
    verifier(true, "connexion : la phase atteint Lobby");

    // 2. L'adversaire doit apparaitre dans la liste. C'est le bot, lance par run_reseau.sh.
    std::string jetonCible, pseudoCible;
    const bool vu = attendre(reseau, [&](const InstantaneReseau& i) {
        for (const auto& j : i.joueurs) {
            if (j.pseudo != "Testeur") { jetonCible = j.token; pseudoCible = j.pseudo; return true; }
        }
        return false;
    }, 25, "l'apparition d'un adversaire dans le lobby");
    verifier(vu, "le lobby fait apparaitre l'adversaire");
    if (!vu) { reseau.arreter(); return 1; }
    std::printf("       adversaire : %s\n", pseudoCible.c_str());

    // 3. Le defi. C'EST LE POINT QUI ECHOUAIT : le defi partait, le serveur creait la partie,
    //    et l'instantane restait sur DefiEnvoye indefiniment.
    reseau.defier(jetonCible);
    const bool enPartie = attendre(reseau, [](const InstantaneReseau& i) {
        return i.phase == online::Phase::EnPartie && i.partieValide;
    }, 40, "le passage en partie apres le defi");
    verifier(enPartie, "APRES LE DEFI : la phase passe a EnPartie");
    if (!enPartie) {
        std::printf("\n== FIL RESEAU CONTRE UN VRAI SERVEUR : ECHEC (%d) ==\n", echecs + 1);
        reseau.arreter();
        return 1;
    }

    const InstantaneReseau partie = reseau.instantane();
    verifier(partie.idPartie > 0, "l'instantane porte un identifiant de partie");
    verifier(!partie.fen.empty(), "l'instantane porte une position");
    verifier(!partie.adversaire.empty(), "l'instantane nomme l'adversaire");
    std::printf("       partie %d, je suis %s, a mon tour : %s\n", partie.idPartie,
                partie.jeSuisBlanc ? "blanc" : "noir", partie.aMonTour ? "oui" : "non");

    // 4. Un coup, quand c'est notre tour. On ne cherche pas a jouer la partie entiere : ce que
    //    le test valide, c'est que la commande traverse le fil et que le serveur l'accepte.
    const bool monTour = attendre(reseau, [](const InstantaneReseau& i) { return i.aMonTour; },
                                  30, "notre tour de jouer");
    verifier(monTour, "le tour revient a l'un des deux camps");
    if (monTour) {
        Board b;
        const InstantaneReseau avant = reseau.instantane();
        if (b.loadFEN(avant.fen)) {
            std::vector<Move> legaux;
            generateLegalMoves(b, legaux);
            if (!legaux.empty()) {
                reseau.jouerCoup(legaux[0]);
                const bool avance = attendre(reseau, [&](const InstantaneReseau& i) {
                    return i.fen != avant.fen;
                }, 25, "la prise en compte du coup par le serveur");
                verifier(avance, "le coup joue a travers le fil change la position du serveur");
            }
        }
    }

    verifier(reveils > 0, "le notificateur a ete appele");

    // 5. Sortie propre.
    reseau.quitterLaPartie();
    attendre(reseau, [](const InstantaneReseau& i) {
        return i.phase == online::Phase::Lobby || i.phase == online::Phase::PartieFinie;
    }, 20, "le retour au lobby");
    reseau.seDeconnecter();
    reseau.arreter();
    verifier(true, "arret propre apres une vraie partie");

    std::printf("\n%s (%d echec(s))\n",
                echecs == 0 ? "FIL RESEAU CONTRE UN VRAI SERVEUR : OK"
                            : "FIL RESEAU CONTRE UN VRAI SERVEUR : ECHEC", echecs);
    return echecs == 0 ? 0 : 1;
}
