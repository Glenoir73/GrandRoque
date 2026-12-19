// SPDX-License-Identifier: GPL-3.0-or-later
// Banc d'essai de l'évaluation NNUE (core/engine/nnue.cpp).
//
//   test_nnue <reseau.bin> <echelle>                 : vérifications internes (voir plus bas)
//   test_nnue <reseau.bin> <echelle> --fen < fens    : écrit l'évaluation de chaque FEN lue,
//                                                      pour comparaison avec une référence
//
// Vérifications : la note du moteur doit égaler (à l'arrondi près) une référence en virgule
// flottante lue directement dans le fichier ; et la mise à jour INCRÉMENTALE de l'accumulateur pendant une recherche
// doit donner exactement la même note qu'un recalcul complet, dans toutes les situations :
// prises, promotions (avec ou sans prise), prise en passant, roques des deux côtés, coup nul,
// et retours en arrière (unmakeMove) à toutes les profondeurs.
#include "../engine/board.h"
#include "../engine/eval.h"
#include "../engine/nnue.h"
#include "../engine/search.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <random>
#include <functional>
#include <string>
#include <vector>

static int g_echecs = 0;

// Copie non suivie : son évaluation recalcule l'accumulateur en entier.
static int evalComplete(const Board& b) { Board copie = b; return nnue::evaluer(copie); }

// ---- Référence indépendante ----
// Calcule la note directement depuis les octets du fichier (disposition de bullet), en virgule
// flottante : vérifie à la fois la lecture des poids et l'arithmétique entière du moteur.
static std::vector<uint8_t> g_fichier;
static int g_hl = 0, g_ns = 1, g_nr = 1;
static int16_t lire16(size_t octet) { return (int16_t)(uint16_t)(g_fichier[octet] | (g_fichier[octet + 1] << 8)); }

static double reference(const Board& b, int echelle) {
    const int hl = g_hl;
    const size_t o0b = 2ull * g_nr * nnue::ENTREES * hl, o1w = o0b + 2ull * hl, o1b = o1w + 2ull * g_ns * 2 * hl;
    std::vector<double> acc[2];
    for (int pers = 0; pers < 2; pers++) {
        acc[pers].assign(hl, 0.0);
        for (int i = 0; i < hl; i++) acc[pers][i] = lire16(o0b + 2 * i);
        for (int e : nnue::entreesActives(b, pers))
            for (int i = 0; i < hl; i++) acc[pers][i] += lire16(2 * ((size_t)e * hl + i));
    }
    const int nous = b.sideToMove, eux = 1 - nous;
    const int s = g_ns == 1 ? 0 : std::clamp((__builtin_popcountll(b.allOccupied) - 2) / 4, 0, nnue::SEAUX_MAX - 1);
    auto cr = [](double v) { return std::clamp(v / nnue::QA, 0.0, 1.0); };
    double z = 0;
    for (int c = 0; c < 2; c++) {
        const std::vector<double>& a = acc[c == 0 ? nous : eux];
        for (int i = 0; i < hl; i++) z += cr(a[i]) * cr(a[i]) * lire16(o1w + 2 * ((size_t)s * 2 * hl + c * hl + i)) / (double)nnue::QB;
    }
    z += lire16(o1b + 2 * s) / ((double)nnue::QA * nnue::QB);
    return std::clamp(z * echelle, -20000.0, 20000.0) * (b.sideToMove == WHITE ? 1 : -1);
}

static double g_ecartMax = 0;
static int g_echelleTest = 154;
static void verifier(const Board& b, const char* ou) {
    if (g_hl) g_ecartMax = std::max(g_ecartMax, std::fabs(reference(b, g_echelleTest) - evalComplete(b)));
    const int inc = nnue::evaluer(b), ref = evalComplete(b);
    if (inc != ref) {
        if (++g_echecs <= 10) std::printf("ÉCHEC (%s) : incrémental %d, complet %d\n", ou, inc, ref);
    }
}

// Parcours aléatoire : descend, remonte, joue parfois un coup nul. Chaque position est vérifiée,
// et l'évaluation n'est pas demandée à chaque nœud : la mise à jour paresseuse doit aussi
// rattraper plusieurs coups d'un coup.
static void parcourir(Board& b, std::mt19937& rng, int profondeur) {
    if (profondeur <= 0) return;
    std::vector<Move> coups;
    generateLegalMoves(b, coups);
    if (coups.empty()) return;
    const int essais = 1 + (int)(rng() % 3);
    for (int k = 0; k < essais; k++) {
        const Move m = coups[rng() % coups.size()];
        Undo u;
        b.makeMove(m, u);
        if (rng() % 2) verifier(b, "après coup");
        if (rng() % 8 == 0 && !b.inCheck(b.sideToMove)) {
            Board::NullUndo nu;
            b.makeNullMove(nu);
            verifier(b, "coup nul");
            parcourir(b, rng, profondeur - 2);
            b.unmakeNullMove(nu);
        } else {
            parcourir(b, rng, profondeur - 1);
        }
        b.unmakeMove(m, u);
        if (rng() % 2) verifier(b, "après retour");
    }
}

int main(int argc, char** argv) {
    if (argc < 3) { std::fprintf(stderr, "usage : test_nnue <reseau.bin | --aleatoire> <echelle> [--fen]\n"); return 2; }
    initAttackTables(); initZobrist();
    std::string arg1 = argv[1];
    if (arg1.rfind("--aleatoire", 0) == 0) {
        // Réseau aux poids aléatoires mais réalistes : suffit à vérifier la mécanique
        // (indices, mises à jour incrémentales, seaux) sans dépendre d'un fichier entraîné.
        // --aleatoire=512x8 choisit l'architecture (256 par défaut).
        // --aleatoire=256x8k4 : 256 neurones, 8 seaux de sortie, 4 seaux de roi
        int hl = 256, ns = 1, nr = 1;
        if (arg1.size() > 12) {
            hl = std::atoi(arg1.c_str() + 12);
            ns = arg1.find("x8") != std::string::npos ? 8 : 1;
            nr = arg1.find("k4") != std::string::npos ? 4 : arg1.find("k8") != std::string::npos ? 8 : 1;
        }
        std::mt19937 g(42);
        std::vector<uint8_t> octets(nnue::taillePoids(hl, ns, nr) + 30);   // + bourrage, comme bullet
        auto ecrire = [&octets](size_t i, int v) { octets[2 * i] = (uint8_t)(v & 0xFF); octets[2 * i + 1] = (uint8_t)((v >> 8) & 0xFF); };
        size_t i = 0;
        for (int k = 0; k < nr * nnue::ENTREES * hl; k++) ecrire(i++, (int)(g() % 81) - 40);
        for (int k = 0; k < hl; k++) ecrire(i++, (int)(g() % 121));
        for (int k = 0; k < ns * 2 * hl; k++) ecrire(i++, (int)(g() % 255) - 127);
        for (int k = 0; k < ns; k++) ecrire(i++, (int)(g() % 60001) - 30000);
        if (!nnue::chargerMemoire(octets.data(), octets.size()) || nnue::cachee() != hl || nnue::seaux() != ns || nnue::seauxRoi() != nr) {
            std::printf("architecture %d/%d/%d non reconnue\n", hl, ns, nr); return 1;
        }
        g_fichier = octets; g_hl = hl; g_ns = ns; g_nr = nr;
        std::printf("réseau aléatoire %d neurones, %d seau(x) de sortie, %d seau(x) de roi\n", hl, ns, nr);
    } else if (!nnue::charger(argv[1])) { std::printf("réseau illisible : %s\n", argv[1]); return 1; }
    nnue::definirEchelle(std::atoi(argv[2]));
    g_echelleTest = std::atoi(argv[2]);

    if (argc > 3 && std::string(argv[3]) == "--fen") {
        std::string fen;
        while (std::getline(std::cin, fen)) {
            if (fen.empty()) continue;
            Board b; b.loadFEN(fen);
            std::printf("%d\n", nnue::evaluer(b));
        }
        return 0;
    }

    // Positions de départ choisies pour couvrir les coups spéciaux
    const char* fens[] = {
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
        "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",   // roques, prises
        "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",                              // en passant
        "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1",        // promotions
        "n1n5/PPPk4/8/8/8/8/4Kppp/5N1N b - - 0 1",                                // promotions avec prise
        "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8",
        // Rois mobiles près du centre : changements de seau de roi et de côté (colonnes d/e)
        "8/2p2k2/8/3PK3/8/8/5P2/8 w - - 0 1",
        "4k3/8/8/3K4/8/8/8/4R3 b - - 0 1",
    };
    void* pile = nnue::nouvellePile();
    std::mt19937 rng(12345);
    int positions = 0;
    for (const char* fen : fens) {
        for (int rep = 0; rep < 20; rep++) {
            Board b; b.loadFEN(fen);
            nnue::suivrePlateau(b, pile);
            verifier(b, "racine");
            parcourir(b, rng, 7);
            verifier(b, "racine après parcours");
            nnue::arreterSuivi(b);
            positions++;
        }
    }

    // Une vraie recherche avec le réseau : elle doit aboutir, et laisser la pile en équilibre
    // (sinon la vérification de la racine ci-dessus, refaite après, échouerait).
    Board b; b.loadFEN(fens[1]);
    initTranspositionTable(16);
    SearchResult r = searchBestMove(b, 8, 2000, {}, nullptr);
    std::printf("recherche profondeur %d : %s, score %d, %llu nœuds\n", r.depthReached,
                r.bestMove.toUCI().c_str(), r.score, (unsigned long long)r.nodes);
    nnue::suivrePlateau(b, pile);
    verifier(b, "racine après recherche");
    nnue::arreterSuivi(b);

    if (g_hl) {
        std::printf("écart maximal avec la référence en virgule flottante %.2f cp\n", g_ecartMax);
        if (g_ecartMax > 3.0) { std::printf("ÉCHEC : écart trop grand\n"); return 1; }
    }
    if (g_echecs) { std::printf("%d écarts entre incrémental et complet\n", g_echecs); return 1; }
    std::printf("OK : incrémental identique au calcul complet (%d parcours aléatoires)\n", positions);
    return 0;
}
