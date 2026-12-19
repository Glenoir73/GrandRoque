// SPDX-License-Identifier: GPL-3.0-or-later
// test_moteur_serialise.cpp — Le moteur n'est pas reentrant : on le prouve, puis on prouve
// que le verrou du client Qt y remedie.
//
// CE QUI EST ARRIVE
// Le client Qt lancait, a chaque coup joue, une recherche ET une evaluation. Les deux entrent
// dans search.cpp, qui garde son etat dans des variables GLOBALES : table de transposition,
// g_history, killers, table d'historique. Deux fils a l'interieur en meme temps font des
// push_back et des pop_back concurrents sur g_history, dont la reallocation laisse l'autre fil
// parcourir de la memoire liberee. Resultat : « Erreur de segmentation » des le premier coup.
//
// Copier la position n'y change RIEN, et c'est le piege : chaque fil avait bien sa copie du
// Board, ce qui donne l'illusion de l'independance. L'etat partage n'est pas la position,
// c'est le moteur lui-meme.
//
// CE QUE CE TEST VERIFIE
//   1. deux fils serialises par un verrou traversent le moteur sans course ;
//   2. leurs resultats sont ceux d'un appel seul — le verrou ne change pas le jeu ;
//   3. la discipline de copie : la recherche ne lit jamais l'etat vivant du Game.
//
// A lancer sous ThreadSanitizer : c'est run.sh qui s'en charge. Sans sanitizer, le test passe
// aussi, mais il ne prouve plus grand-chose — une course ne se manifeste pas a tous les coups.
#include "../../core/game/game.h"
#include "../../core/engine/search.h"

#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>

static int echecs = 0;

static void verifier(bool condition, const char* quoi) {
    std::printf("  %-4s %s\n", condition ? "ok" : "ECHEC", quoi);
    if (!condition) ++echecs;
}

int main() {
    std::printf("\n== MOTEUR SERIALISE ==\n");

    Game::initEngineOnce();

    Game jeu;
    jeu.setNiveau(Level::Facile);          // niveau bride : rapide, suffisant pour l'exercice

    // Reference : la meme evaluation, calculee seule, sans aucun fil concurrent.
    const Board position = jeu.board();
    const std::vector<uint64_t> hashes = jeu.hashHistory();
    const int evalSeule = evaluerPosition(position, hashes);

    // Le verrou du client : un seul fil a la fois dans le moteur.
    std::mutex mutexMoteur;

    int evalConcurrente = 0;
    Move coupTrouve{};
    bool coupValide = false;

    std::thread recherche([&] {
        for (int i = 0; i < 12; i++) {
            // La discipline de copie : le fil travaille sur SA copie, prise avant son
            // lancement, et ne touche jamais au Game.
            Board b = position;
            std::lock_guard<std::mutex> v(mutexMoteur);
            int prof = 0; uint64_t noeuds = 0; int score = 0;
            const Move m = choisirCoupMoteur(b, hashes, Level::Facile, &prof, &noeuds, &score);
            if (m.from >= 0) { coupTrouve = m; coupValide = true; }
        }
    });

    std::thread evaluation([&] {
        for (int i = 0; i < 12; i++) {
            Board b = position;
            std::lock_guard<std::mutex> v(mutexMoteur);
            evalConcurrente = evaluerPosition(b, hashes);
        }
    });

    recherche.join();
    evaluation.join();

    verifier(true, "24 traversees du moteur sur deux fils, sans plantage");
    verifier(coupValide, "la recherche rend un coup");

    // Le verrou serialise, il ne perturbe pas : l'evaluation obtenue en concurrence doit rester
    // celle d'une recherche normale. Elle n'est pas forcement identique au centipion pres :
    // evaluerPosition est bornee a 200 ms, et sous ThreadSanitizer (~10 fois plus lent) la
    // profondeur atteinte depend de ce que la table de transposition contient deja. Un etat
    // global corrompu donnerait en revanche un score aberrant.
    verifier(std::abs(evalConcurrente - evalSeule) <= 50,
             "l'evaluation concurrente reste coherente avec l'evaluation seule");
    if (evalConcurrente != evalSeule)
        std::printf("       seule %d, concurrente %d\n", evalSeule, evalConcurrente);

    // La position du jeu n'a pas bouge : aucun des deux fils n'y a touche.
    verifier(jeu.board().hashKey == position.hashKey,
             "l'etat du Game est intact apres les deux fils");

    // Et le coup rendu doit etre legal dans la position de depart : un coup absurde
    // signalerait que l'etat du moteur a ete corrompu par l'autre fil.
    if (coupValide) {
        Board b = position;
        std::vector<Move> legaux;
        generateLegalMoves(b, legaux);
        bool trouve = false;
        for (const Move& m : legaux)
            if (m.from == coupTrouve.from && m.to == coupTrouve.to) { trouve = true; break; }
        verifier(trouve, "le coup rendu est legal dans la position de depart");
    }

    std::printf("\n%s (%d echec(s))\n",
                echecs == 0 ? "MOTEUR SERIALISE : OK" : "MOTEUR SERIALISE : ECHEC", echecs);
    return echecs == 0 ? 0 : 1;
}
