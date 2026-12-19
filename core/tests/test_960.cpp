// SPDX-License-Identifier: GPL-3.0-or-later
// test_960.cpp — Chess960 : génération des coups, roques, FEN, hachage et suivi NNUE.
//
// Outil en ligne de commande, piloté par test_960.py (qui compare à python-chess), et test
// autonome de cohérence :
//   test_960 coups            lit des FEN sur l'entrée, écrit pour chacune ses coups légaux
//                             (notation UCI « le roi prend sa tour »), triés, sur une ligne
//   test_960 perft N          lit des FEN, écrit perft(N) de chacune
//   test_960 marche [graine]  parties aléatoires depuis les 960 positions de départ : à chaque
//                             coup, hachage = recalcul complet, FEN aller-retour exact, évaluation
//                             NNUE incrémentale = calcul complet ; puis tout défait, position
//                             d'origine retrouvée
#include "../engine/board.h"
#include "../engine/nnue.h"
#include "../game/game.h"

#include <algorithm>
#include <cstdio>
#include <iostream>
#include <random>
#include <string>
#include <vector>

// Position de départ Chess960 numéro n (0–959, numérotation de Scharnagl).
static std::string depart960(int n) {
    char r[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    auto libre = [&](int k) {   // k-ième case libre
        for (int f = 0; f < 8; f++) if (!r[f] && k-- == 0) return f;
        return -1;
    };
    r[(n % 4) * 2 + 1] = 'B'; n /= 4;
    r[(n % 4) * 2] = 'B'; n /= 4;
    r[libre(n % 6)] = 'Q'; n /= 6;
    static const int CAVALIERS[10][2] = {{0,1},{0,2},{0,3},{0,4},{1,2},{1,3},{1,4},{2,3},{2,4},{3,4}};
    const int c1 = CAVALIERS[n][0], c2 = CAVALIERS[n][1];
    const int f2 = libre(c2), f1 = libre(c1);
    r[f2] = 'N'; r[f1] = 'N';
    r[libre(0)] = 'R'; r[libre(0)] = 'K'; r[libre(0)] = 'R';
    std::string blancs(r, 8), noirs = blancs;
    for (char& c : noirs) c = (char)(c - 'A' + 'a');
    return noirs + "/pppppppp/8/8/8/8/PPPPPPPP/" + blancs + " w KQkq - 0 1";
}

static bool charger(Board& b, const std::string& fen) {
    if (!b.loadFEN(fen)) return false;
    b.chess960 = true;
    return true;
}

static int marche(unsigned graine) {
    std::mt19937 rng(graine);
    void* pile = nnue::nouvellePile();
    int erreurs = 0;
    long coups = 0, roques = 0;
    for (int n = 0; n < 960; n++) {
        Board b;
        charger(b, depart960(n));
        const std::string fenDepart = b.toFEN();
        nnue::suivrePlateau(b, pile);
        std::vector<std::pair<Move, Undo>> joues;
        for (int ply = 0; ply < 120; ply++) {
            std::vector<Move> legaux;
            generateLegalMoves(b, legaux);
            if (legaux.empty()) break;
            // Roque joué de préférence quand il est possible : c'est ce qu'on veut éprouver
            std::vector<Move> rq;
            for (const Move& m : legaux) if (m.isCastleKingside || m.isCastleQueenside) rq.push_back(m);
            const Move m = (!rq.empty() && rng() % 2) ? rq[rng() % rq.size()] : legaux[rng() % legaux.size()];
            if (m.isCastleKingside || m.isCastleQueenside) roques++;
            Undo u;
            b.makeMove(m, u);
            joues.push_back({m, u});
            coups++;
            if (b.hashKey != computeHashFromScratch(b)) {
                if (erreurs++ < 10) std::printf("hachage faux après %s : %s\n", m.toUCI().c_str(), b.toFEN().c_str());
            }
            Board relu;
            const std::string fen = b.toFEN();
            if (!charger(relu, fen) || relu.toFEN() != fen) {
                if (erreurs++ < 10) std::printf("FEN aller-retour faux : %s -> %s\n", fen.c_str(), relu.toFEN().c_str());
            }
            Board copie = b;   // copie non suivie : évaluation complète
            const int inc = nnue::evaluer(b), complet = nnue::evaluer(copie);
            if (inc != complet) {
                if (erreurs++ < 10) std::printf("NNUE incrémental %d ≠ complet %d : %s\n", inc, complet, fen.c_str());
            }
        }
        while (!joues.empty()) { b.unmakeMove(joues.back().first, joues.back().second); joues.pop_back(); }
        if (b.toFEN() != fenDepart || b.hashKey != computeHashFromScratch(b)) {
            if (erreurs++ < 10) std::printf("position %d non restaurée : %s\n", n, b.toFEN().c_str());
        }
        nnue::arreterSuivi(b);
    }
    nnue::libererPile(pile);
    std::printf("%ld coups joués (%ld roques) sur les 960 départs : %s\n", coups, roques,
                erreurs ? "ERREURS" : "OK");
    return erreurs ? 1 : 0;
}

int main(int argc, char** argv) {
    Game::initEngineOnce();
    const std::string mode = argc > 1 ? argv[1] : "marche";
    if (mode == "marche") return marche(argc > 2 ? (unsigned)std::stoul(argv[2]) : 1);
    if (mode == "depart") {       // FEN des positions de départ demandées (contrôle)
        for (int i = 2; i < argc; i++) std::printf("%s\n", depart960(std::stoi(argv[i])).c_str());
        return 0;
    }
    std::string fen;
    while (std::getline(std::cin, fen)) {
        if (fen.empty()) continue;
        Board b;
        if (!charger(b, fen)) { std::printf("FEN refusée\n"); continue; }
        if (mode == "coups") {
            std::vector<Move> legaux;
            generateLegalMoves(b, legaux);
            std::vector<std::string> s;
            for (const Move& m : legaux) s.push_back(m.toUCI());
            std::sort(s.begin(), s.end());
            for (size_t i = 0; i < s.size(); i++) std::printf("%s%s", i ? " " : "", s[i].c_str());
            std::printf("\n");
        } else if (mode == "perft") {
            std::printf("%llu\n", (unsigned long long)perft(b, argc > 2 ? std::stoi(argv[2]) : 3));
        }
        std::fflush(stdout);
    }
    return 0;
}
