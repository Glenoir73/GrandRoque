// SPDX-License-Identifier: GPL-3.0-or-later
// test_entrees.cpp - Compare les entrées actives de la première couche calculées par le moteur
// avec celles de bullet (sortie de nnue/entrainement : programme « entrees »).
//
//   test_entrees <768 | k4 | k8> <positions.txt> <entrees_bullet.txt>
//
// Pour chaque position : entrées du camp au trait puis de l'autre camp, triées, au format
// « a b c … ; x y z … ». Un seul écart signale une différence de convention (case, couleur,
// seau du roi, symétrie) entre l'entraînement et le moteur. Voir nnue/verifier_entrees.sh.
#include "../engine/bitboard.h"
#include "../engine/board.h"
#include "../engine/nnue.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

static std::string texte(std::vector<int> v) {
    std::sort(v.begin(), v.end());
    std::string s;
    for (size_t i = 0; i < v.size(); i++) s += (i ? " " : "") + std::to_string(v[i]);
    return s;
}

int main(int argc, char** argv) {
    if (argc != 4) { std::fprintf(stderr, "usage : test_entrees <768|k4|k8> <positions.txt> <entrees_bullet.txt>\n"); return 2; }
    initAttackTables(); initZobrist();
    // Réseau nul de l'architecture voulue : seule la façon de numéroter les entrées compte ici
    const std::string mode = argv[1];
    const int nr = mode == "k4" ? 4 : mode == "k8" ? 8 : 1;
    std::vector<uint8_t> nul(nnue::taillePoids(256, 8, nr), 0);
    if (!nnue::chargerMemoire(nul.data(), nul.size()) || nnue::seauxRoi() != nr) { std::printf("chargement impossible\n"); return 1; }

    std::ifstream fp(argv[2]), fb(argv[3]);
    std::string fen, attendu;
    int n = 0, ecarts = 0;
    while (std::getline(fp, fen) && std::getline(fb, attendu)) {
        if (fen.empty()) continue;
        Board b;
        if (!b.loadFEN(fen)) { std::printf("FEN illisible : %s\n", fen.c_str()); return 1; }
        const int stm = b.sideToMove;
        const std::string obtenu = texte(nnue::entreesActives(b, stm)) + " ; " + texte(nnue::entreesActives(b, 1 - stm));
        n++;
        if (obtenu != attendu && ++ecarts <= 5)
            std::printf("ÉCART %s\n  bullet : %s\n  moteur : %s\n", fen.c_str(), attendu.c_str(), obtenu.c_str());
    }
    if (ecarts) { std::printf("%d écart(s) sur %d positions\n", ecarts, n); return 1; }
    std::printf("ENTRÉES %s : identiques à bullet sur %d positions\n", argv[1], n);
    return 0;
}
