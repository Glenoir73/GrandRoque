// SPDX-License-Identifier: GPL-3.0-or-later
// test_finales.cpp — Finales élémentaires : le moteur doit les GAGNER, pas seulement les
// évaluer « +9 ». Avant la connaissance des finales (eval.cpp) et la correction des scores de
// mat dans la table de transposition (search.cpp), roi + dame contre roi finissait en nulle
// par répétition.
#include "../engine/board.h"
#include "../engine/eval.h"
#include "../engine/search.h"
#include <cstdio>
#include <vector>

static int echecs = 0;
static void verifie(bool ok, const char* quoi) {
    printf("  %s %s\n", ok ? "ok  " : "ECHEC", quoi);
    if (!ok) echecs++;
}

// Fait jouer le moteur contre lui-même ; rend le nombre de coups jusqu'au mat, ou -1.
static int coupsAvantMat(const char* fen, int ms, int maxCoups) {
    Board b; b.loadFEN(fen);
    initTranspositionTable(64);
    std::vector<uint64_t> h{b.hashKey};
    for (int ply = 0; ply < 2 * maxCoups; ply++) {
        std::vector<Move> l; generateLegalMoves(b, l);
        if (l.empty()) return b.inCheck(b.sideToMove) ? (ply + 1) / 2 : -1;
        if (b.halfmoveClock >= 100) return -1;
        int rep = 0; for (uint64_t x : h) if (x == b.hashKey) rep++;
        if (rep >= 3) return -1;
        SearchResult r = searchBestMove(b, 64, ms, h, nullptr);
        Undo u; b.makeMove(r.bestMove, u); h.push_back(b.hashKey);
    }
    return -1;
}

int main() {
    initAttackTables(); initZobrist();

    printf("--- Roi + pion contre roi : verdict exact ---\n");
    struct { const char* fen; bool gain; const char* quoi; } kpk[] = {
        {"4k3/8/4K3/4P3/8/8/8/8 w - - 0 1", true,  "roi sur la 6e devant son pion : gain"},
        {"4k3/8/4K3/4P3/8/8/8/8 b - - 0 1", true,  "idem, Noirs au trait : gain"},
        {"8/4k3/8/8/8/8/4P3/4K3 w - - 0 1", false, "roi adverse devant le pion : nulle"},
        {"k7/8/1K6/P7/8/8/8/8 w - - 0 1",   false, "pion de tour, roi dans le coin : nulle"},
        {"8/8/1k6/8/8/8/6P1/6K1 w - - 0 1", true,  "roi adverse hors du carré : gain"},
        {"8/8/8/8/8/4k3/4p3/4K3 w - - 0 1", false, "même règle pour les Noirs : nulle"},
    };
    for (auto& t : kpk) {
        Board b; b.loadFEN(t.fen);
        verifie((evaluate(b) != 0) == t.gain, t.quoi);
    }

    printf("--- Le moteur conclut (300 ms par coup) ---\n");
    int n = coupsAvantMat("8/8/8/4k3/8/8/8/K6Q w - - 0 1", 300, 30);
    verifie(n > 0, n > 0 ? "roi + dame contre roi : mat" : "roi + dame contre roi : PAS de mat");
    n = coupsAvantMat("8/8/8/4k3/8/8/8/K6R w - - 0 1", 300, 45);
    verifie(n > 0, n > 0 ? "roi + tour contre roi : mat" : "roi + tour contre roi : PAS de mat");

    printf("\n%s (%d echec(s))\n", echecs == 0 ? "FINALES : OK" : "FINALES : ECHEC", echecs);
    return echecs == 0 ? 0 : 1;
}
