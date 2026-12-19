// SPDX-License-Identifier: GPL-3.0-or-later
// test_fen.cpp — loadFEN et toFEN doivent s'annuler l'un l'autre.
//
// L'export FEN a ete ecrit pour l'adaptateur UCI, mais il sert surtout de FILET : une position
// se compare alors en une ligne, au lieu de confronter des bitboards. Encore faut-il qu'il
// soit juste, et une erreur de rangee ou de droit de roque y est facile a commettre sans que
// rien ne la signale — le moteur continuerait a jouer, simplement depuis une autre position.
//
// D'ou l'aller-retour : charger une FEN, la reexporter, et exiger la chaine EXACTE. C'est plus
// exigeant que de comparer deux positions, et cela attrape aussi les champs qu'une comparaison
// de pieces ignorerait : trait, droits de roque, case de prise en passant, pendule des
// cinquante coups, numero du coup.
#include "../engine/board.h"
#include "../game/game.h"

#include <cstdio>
#include <string>
#include <vector>

static int echecs = 0;

static void allerRetour(const char* fen, const char* quoi) {
    Board b;
    if (!b.loadFEN(fen)) {
        std::printf("  ECHEC %s : loadFEN refuse [%s]\n", quoi, fen);
        ++echecs;
        return;
    }
    const std::string sortie = b.toFEN();
    if (sortie != fen) {
        std::printf("  ECHEC %s\n       entree [%s]\n       sortie [%s]\n", quoi, fen, sortie.c_str());
        ++echecs;
        return;
    }
    std::printf("  ok   %s\n", quoi);
}

int main() {
    std::printf("\n== ALLER-RETOUR FEN ==\n");
    Game::initEngineOnce();

    allerRetour("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
                "position initiale");
    allerRetour("rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1",
                "case de prise en passant");
    allerRetour("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1",
                "tous les droits de roque");
    allerRetour("r3k2r/8/8/8/8/8/8/R3K2R w Kq - 12 34",
                "droits partiels, pendule et numero de coup");
    allerRetour("4k3/8/8/8/8/8/8/4K3 b - - 99 150",
                "aucun droit, pendule elevee");
    allerRetour("4k3/P7/8/8/8/8/7p/4K3 w - - 0 1",
                "pions sur la rangee de promotion");
    allerRetour("4k3/8/8/8/8/8/8/QQQKQQQQ w - - 0 1",
                "rangee pleine, sans case vide");
    allerRetour("qqqkqqqq/8/8/8/8/8/8/4K3 b - - 0 1",
                "rangee pleine en haut : controle de l'ordre des rangees");
    allerRetour("1q1q1q1k/8/8/8/8/8/8/4K3 w - - 0 1",
                "alternance piece/vide : controle du comptage");

    // Apres un coup joue, l'export doit refleter le nouvel etat — y compris la perte des
    // droits de roque et l'incrementation du numero de coup.
    {
        Board b;
        b.loadFEN("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1");
        std::vector<Move> legaux;
        generateLegalMoves(b, legaux);
        const Move* roque = nullptr;
        for (const Move& m : legaux) if (m.isCastleKingside) { roque = &m; break; }
        if (!roque) { std::printf("  ECHEC le petit roque devrait etre legal ici\n"); ++echecs; }
        else {
            Undo u;
            b.makeMove(*roque, u);
            const std::string apres = b.toFEN();
            const bool ok = apres == "r3k2r/8/8/8/8/8/8/R4RK1 b kq - 1 1";
            std::printf("  %-4s le petit roque blanc : droits perdus, trait aux Noirs\n",
                        ok ? "ok" : "ECHEC");
            if (!ok) { std::printf("       obtenu [%s]\n", apres.c_str()); ++echecs; }
        }
    }

    // Et une FEN invalide doit etre refusee, non silencieusement acceptee.
    {
        const char* mauvaises[] = {
            "", "pas une fen",
            "8/8/8/8/8/8/8 w - - 0 1",                                   // sept rangees
            "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR x KQkq - 0 1",  // trait inconnu
            "rnbqkbnr/ppppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w - - 0 1",    // neuf pions
            "4k3/8/8/8/8/8/8/8 w - - 0 1",                               // pas de roi blanc
            "8/8/8/8/8/8/8/4K3 w - - 0 1",                               // pas de roi noir
            "4k3/8/8/8/8/8/8/3KK3 w - - 0 1",                            // deux rois blancs
            "4k3/8/8/8/8/8/8/4K3 w Z - 0 1",                             // droit de roque absurde
            "4k3/8/8/8/8/8/8/4K3 w - z9 0 1",                            // case ep absurde
        };
        for (const char* f : mauvaises) {
            Board b;
            const bool refuse = !b.loadFEN(f);
            std::printf("  %-4s refuse [%s]\n", refuse ? "ok" : "ECHEC", f);
            if (!refuse) ++echecs;
        }
    }

    std::printf("\n%s (%d echec(s))\n",
                echecs == 0 ? "ALLER-RETOUR FEN : OK" : "ALLER-RETOUR FEN : ECHEC", echecs);
    return echecs == 0 ? 0 : 1;
}
