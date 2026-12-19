// SPDX-License-Identifier: GPL-3.0-or-later
// valider.cpp - Erreur de validation de réseaux NNUE sur des positions jamais vues à l'entraînement.
//
// bullet (révision 5d70177) prévoit un jeu de validation dans ses réglages mais ne le calcule
// pas encore. Ce programme le fait à part : on sauvegarde le réseau souvent pendant
// l'entraînement (6e argument de l'entraînement), puis on mesure chaque sauvegarde sur un jeu
// de validation généré séparément (autre graine, donc d'autres parties).
//
//   valider <validation.txt> <échelle> <poids du résultat> <réseau.bin> [réseau.bin ...]
//
// La mesure est celle de l'entraînement : erreur quadratique entre sigmoïde(éval / échelle) et
// la cible poids × résultat + (1 − poids) × sigmoïde(note de Stockfish / échelle), avec la
// même échelle et le même poids qu'à l'entraînement. L'évaluation est celle du moteur
// (réseau quantifié), donc exactement ce que le moteur verra.
//
// Compilation : voir valider.sh, qui compile et parcourt toutes les sauvegardes d'un entraînement.

#include <cstdlib>
#include "../core/engine/bitboard.h"
#include "../core/engine/board.h"
#include "../core/engine/nnue.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

struct Exemple {
    std::string fen;
    double cible;    // du point de vue des Blancs, entre 0 et 1
};

double sigmoide(double x) { return 1.0 / (1.0 + std::exp(-x)); }

// « …/checkpoints/m200-15/quantised.bin » s'affiche « m200-15 » ; un autre chemin, tel quel.
std::string etiquette(const std::string& chemin) {
    const std::string fin = "/quantised.bin";
    if (chemin.size() > fin.size() && chemin.compare(chemin.size() - fin.size(), fin.size(), fin) == 0) {
        const std::string dossier = chemin.substr(0, chemin.size() - fin.size());
        return dossier.substr(dossier.find_last_of('/') + 1);
    }
    return chemin;
}

bool lireLigne(const std::string& ligne, double echelle, double poids, Exemple& ex) {
    // « FEN | note | résultat » : note en centipions et résultat (1.0 / 0.5 / 0.0) pour les Blancs
    const size_t p1 = ligne.find(" | ");
    if (p1 == std::string::npos) return false;
    const size_t p2 = ligne.find(" | ", p1 + 3);
    if (p2 == std::string::npos) return false;
    try {
        const double note = std::stod(ligne.substr(p1 + 3, p2 - p1 - 3));
        const double resultat = std::stod(ligne.substr(p2 + 3));
        ex.fen = ligne.substr(0, p1);
        ex.cible = poids * resultat + (1.0 - poids) * sigmoide(note / echelle);
    } catch (...) {
        return false;
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 5) {
        std::fprintf(stderr, "usage : %s <validation.txt> <échelle> <poids du résultat> <réseau.bin> [réseau.bin ...]\n", argv[0]);
        return 2;
    }
    const double echelle = std::atof(argv[2]);
    const double poids = std::atof(argv[3]);

    initAttackTables();
    initZobrist();

    // Lecture et contrôle des positions une seule fois : chaque réseau est mesuré sur les mêmes.
    std::ifstream f(argv[1]);
    if (!f) { std::fprintf(stderr, "impossible d'ouvrir %s\n", argv[1]); return 1; }
    std::vector<Exemple> exemples;
    std::vector<Board> plateaux;
    std::string ligne;
    size_t ecartees = 0;
    while (std::getline(f, ligne)) {
        Exemple ex;
        Board b;
        if (!lireLigne(ligne, echelle, poids, ex) || !b.loadFEN(ex.fen)) { ecartees++; continue; }
        exemples.push_back(ex);
        plateaux.push_back(b);
    }
    if (exemples.empty()) { std::fprintf(stderr, "aucune position valide dans %s\n", argv[1]); return 1; }
    std::printf("%zu positions de validation (%zu ligne(s) écartée(s)), échelle %.0f, poids du résultat %.2f\n",
                exemples.size(), ecartees, echelle, poids);

    // Erreur de référence : prédire toujours 0,5 (un réseau qui n'a rien appris).
    double ref = 0;
    for (const Exemple& ex : exemples) ref += (0.5 - ex.cible) * (0.5 - ex.cible);
    ref /= exemples.size();
    std::printf("%-30s %12s\n", "réseau", "erreur ×1000");
    std::printf("%-30s %12.4f\n", "(toujours 0,5)", ref * 1000);

    for (int i = 4; i < argc; i++) {
        const std::string nom = etiquette(argv[i]);
        if (!nnue::charger(argv[i])) { std::printf("%-30s %12s\n", nom.c_str(), "illisible"); continue; }
        nnue::definirEchelle((int)echelle);
        double somme = 0;
        for (size_t k = 0; k < exemples.size(); k++) {
            const double p = sigmoide(nnue::evaluer(plateaux[k]) / echelle);   // éval du point de vue des Blancs
            somme += (p - exemples[k].cible) * (p - exemples[k].cible);
        }
        std::printf("%-30s %12.4f\n", nom.c_str(), somme / exemples.size() * 1000);
        std::fflush(stdout);
    }
    return 0;
}
