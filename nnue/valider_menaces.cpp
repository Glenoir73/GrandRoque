// SPDX-License-Identifier: GPL-3.0-or-later
// valider_menaces.cpp - Erreur de validation des réseaux à seaux de roi (8), avec ou sans entrées
// « menaces » (architectures Nx8k8m de l'entraînement, essai du 20 décembre 2026). Le moteur
// ne lit pas encore ces réseaux : ce programme les évalue lui-même, de zéro à chaque position,
// avec la même arithmétique entière que le moteur. Pour un réseau sans menaces, il doit donner
// exactement le même résultat que valider (contrôle de ce programme).
//
//   valider_menaces <validation.txt> <échelle> <poids du résultat> <réseau.bin> [réseau.bin ...]
//   valider_menaces --entrees <positions.txt>     (entrées actives, comme « entrees k8m »)
//   valider_menaces --fen <réseau.bin> <échelle> < fens.txt   (évaluation, point de vue des Blancs)
//
// Compilation : voir verifier_menaces.sh (programme nnue/valider_menaces, ignoré par git).
#include "menaces.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr int QA = 255, QB = 64, SEAUX = 8, ROI = 8;
constexpr uint8_t DISPOSITION_ROI8[32] = {
    0, 0, 1, 2,  3, 3, 4, 4,  5, 5, 5, 5,  5, 5, 5, 5,
    6, 6, 6, 6,  6, 6, 6, 6,  7, 7, 7, 7,  7, 7, 7, 7,
};

// Entrées actives du camp `pers` (WHITE ou BLACK), comme ChessMenaces de l'entraînement.
int entrees(const Board& b, int pers, bool avecMenaces, int* out) {
    const int ksq = bitScanForward(b.pieces[pers][KING]);
    const int rel = pers == WHITE ? ksq : (ksq ^ 56);
    static constexpr int MIROIR[8] = {0, 1, 2, 3, 3, 2, 1, 0};
    const int sym = (rel & 7) > 3 ? 7 : 0;
    const int base = 768 * DISPOSITION_ROI8[(rel >> 3) * 4 + MIROIR[rel & 7]];
    auto ind = [&](int c, int t, int sq) { return (384 * (c != pers) + 64 * t + (pers == WHITE ? sq : (sq ^ 56))) ^ sym; };
    int n = 0;
    for (int c = 0; c < 2; c++)
        for (int t = 0; t < 6; t++) {
            Bitboard p = b.pieces[c][t];
            while (p) out[n++] = base + ind(c, t, popLSB(p));
        }
    if (avecMenaces) {
        menaces::EtatPiece e[32];
        const int m = menaces::etats(b, e);
        for (int i = 0; i < m; i++) {
            const int j = ind(e[i].couleur, e[i].type, e[i].sq);
            out[n++] = 768 * (ROI + e[i].etat) + j;
            if (e[i].clouee) out[n++] = 768 * (ROI + menaces::ETATS) + j;
        }
    }
    return n;
}

struct Reseau {
    int hl = 0, blocs = 0;
    std::vector<int16_t> l0w, l0b, l1w, l1b;
    bool charger(const std::string& chemin) {
        std::ifstream f(chemin, std::ios::binary);
        if (!f) return false;
        std::vector<char> o((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        auto taille = [](int h, int bl) { return sizeof(int16_t) * ((size_t)bl * 768 * h + h + (size_t)SEAUX * 2 * h + SEAUX); };
        for (int h : {256, 512, 768, 1024, 1536, 2048})
            for (int bl : {ROI, ROI + menaces::BLOCS})
                if (o.size() >= taille(h, bl) && o.size() < taille(h, bl) + 64) { hl = h; blocs = bl; }
        if (!hl) return false;
        const uint8_t* p = reinterpret_cast<const uint8_t*>(o.data());
        auto lire = [&p](std::vector<int16_t>& v, size_t n) {
            v.resize(n);
            for (size_t i = 0; i < n; i++, p += 2) v[i] = (int16_t)(uint16_t)(p[0] | (p[1] << 8));
        };
        lire(l0w, (size_t)blocs * 768 * hl); lire(l0b, hl); lire(l1w, (size_t)SEAUX * 2 * hl); lire(l1b, SEAUX);
        return true;
    }
    // Évaluation du point de vue du camp au trait, comme nnue::evaluer du moteur.
    int evaluer(const Board& b, int echelle) const {
        const bool m = blocs > ROI;
        std::vector<int32_t> acc[2] = {std::vector<int32_t>(l0b.begin(), l0b.end()), std::vector<int32_t>(l0b.begin(), l0b.end())};
        int idx[80];
        for (int k = 0; k < 2; k++) {
            const int pers = k == 0 ? b.sideToMove : 1 - b.sideToMove;
            const int n = entrees(b, pers, m, idx);
            int32_t* a = acc[k].data();
            for (int i = 0; i < n; i++) {
                const int16_t* w = &l0w[(size_t)idx[i] * hl];
                for (int j = 0; j < hl; j++) a[j] += w[j];
            }
        }
        const int s = std::clamp((popCount(b.allOccupied) - 2) / 4, 0, SEAUX - 1);
        const int16_t* w = &l1w[(size_t)s * 2 * hl];
        int64_t somme = 0;
        for (int k = 0; k < 2; k++)
            for (int j = 0; j < hl; j++) {
                const int32_t x = std::clamp<int32_t>(acc[k][j], 0, QA);
                somme += (int64_t)(int16_t)(x * w[k * hl + j]) * x;
            }
        const int64_t r = (somme / QA + l1b[s]) * echelle / (QA * QB);
        return (int)std::clamp<int64_t>(r, -20000, 20000);
    }
};

double sigmoide(double x) { return 1.0 / (1.0 + std::exp(-x)); }

std::string etiquette(const std::string& chemin) {
    const std::string fin = "/quantised.bin";
    if (chemin.size() > fin.size() && chemin.compare(chemin.size() - fin.size(), fin.size(), fin) == 0) {
        const std::string d = chemin.substr(0, chemin.size() - fin.size());
        return d.substr(d.find_last_of('/') + 1);
    }
    return chemin;
}

}  // namespace

int main(int argc, char** argv) {
    initAttackTables();
    initZobrist();
    if (argc == 3 && std::string(argv[1]) == "--entrees") {
        std::ifstream f(argv[2]);
        std::string fen;
        while (std::getline(f, fen)) {
            if (fen.empty()) continue;
            Board b;
            if (!b.loadFEN(fen)) { std::printf("FEN illisible\n"); continue; }
            std::string ligne;
            for (int k = 0; k < 2; k++) {
                int idx[80];
                const int n = entrees(b, k == 0 ? b.sideToMove : 1 - b.sideToMove, true, idx);
                std::sort(idx, idx + n);
                if (k) ligne += " ;";
                for (int i = 0; i < n; i++) ligne += (i || k ? " " : "") + std::to_string(idx[i]);
            }
            std::printf("%s\n", ligne.c_str());
        }
        return 0;
    }
    if (argc == 4 && std::string(argv[1]) == "--fen") {
        Reseau r;
        if (!r.charger(argv[2])) { std::fprintf(stderr, "réseau illisible : %s\n", argv[2]); return 1; }
        std::string fen;
        while (std::getline(std::cin, fen)) {
            if (fen.empty()) continue;
            Board b;
            if (!b.loadFEN(fen)) { std::printf("?\n"); continue; }
            std::printf("%d\n", r.evaluer(b, std::atoi(argv[3])) * (b.sideToMove == WHITE ? 1 : -1));
        }
        return 0;
    }
    if (argc < 5) {
        std::fprintf(stderr, "usage : %s <validation.txt> <échelle> <poids du résultat> <réseau.bin> [...]\n"
                             "        %s --entrees <positions.txt>\n", argv[0], argv[0]);
        return 2;
    }
    const double echelle = std::atof(argv[2]), poids = std::atof(argv[3]);
    std::ifstream f(argv[1]);
    if (!f) { std::fprintf(stderr, "impossible d'ouvrir %s\n", argv[1]); return 1; }
    std::vector<Board> plateaux;
    std::vector<double> cibles;
    std::string ligne;
    size_t ecartees = 0;
    while (std::getline(f, ligne)) {
        const size_t p1 = ligne.find(" | "), p2 = p1 == std::string::npos ? p1 : ligne.find(" | ", p1 + 3);
        Board b;
        if (p2 == std::string::npos || !b.loadFEN(ligne.substr(0, p1))) { ecartees++; continue; }
        const double note = std::atof(ligne.substr(p1 + 3, p2 - p1 - 3).c_str());
        const double res = std::atof(ligne.substr(p2 + 3).c_str());
        plateaux.push_back(b);
        cibles.push_back(poids * res + (1.0 - poids) * sigmoide(note / echelle));
    }
    if (plateaux.empty()) { std::fprintf(stderr, "aucune position valide\n"); return 1; }
    std::printf("%zu positions de validation (%zu ligne(s) écartée(s)), échelle %.0f, poids du résultat %.2f\n",
                plateaux.size(), ecartees, echelle, poids);
    double ref = 0;
    for (double c : cibles) ref += (0.5 - c) * (0.5 - c);
    std::printf("%-30s %12s\n", "réseau", "erreur ×1000");
    std::printf("%-30s %12.4f\n", "(toujours 0,5)", ref / cibles.size() * 1000);
    const unsigned nf = std::max(1u, std::thread::hardware_concurrency());
    for (int i = 4; i < argc; i++) {
        Reseau r;
        const std::string nom = etiquette(argv[i]);
        if (!r.charger(argv[i])) { std::printf("%-30s %12s\n", nom.c_str(), "illisible"); continue; }
        std::vector<double> partiel(nf, 0.0);
        std::vector<std::thread> fils;
        for (unsigned t = 0; t < nf; t++)
            fils.emplace_back([&, t] {
                for (size_t k = t; k < plateaux.size(); k += nf) {
                    const Board& b = plateaux[k];
                    const int v = r.evaluer(b, (int)echelle) * (b.sideToMove == WHITE ? 1 : -1);
                    const double p = sigmoide(v / echelle);
                    partiel[t] += (p - cibles[k]) * (p - cibles[k]);
                }
            });
        for (auto& th : fils) th.join();
        double somme = 0;
        for (double x : partiel) somme += x;
        std::printf("%-30s %12.4f%s\n", nom.c_str(), somme / plateaux.size() * 1000, r.blocs > ROI ? "   (menaces)" : "");
        std::fflush(stdout);
    }
    return 0;
}
