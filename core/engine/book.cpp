// SPDX-License-Identifier: GPL-3.0-or-later
#include "book.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <vector>
#include <random>
#include <algorithm>

namespace {
    // Cle = hachage Zobrist de la position. On evite ainsi de stocker et comparer des chaines
    // FEN, et on beneficie du hachage deja calcule par le moteur.
    std::unordered_map<uint64_t, std::vector<std::string>> g_book;
    std::mt19937 g_rng{ std::random_device{}() };
}

int openingBookSize() { return (int)g_book.size(); }

static int loadFromStream(std::istream& f) {
    int loaded = 0;
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;

        std::istringstream iss(line);
        // Une FEN complete fait 6 champs, mais on n'a besoin que des 4 premiers
        // (placement, trait, roques, prise en passant) : les compteurs de coups ne changent
        // pas l'identite de la position pour une bibliotheque.
        std::string p1, p2, p3, p4;
        if (!(iss >> p1 >> p2 >> p3 >> p4)) continue;
        std::string fen = p1 + " " + p2 + " " + p3 + " " + p4 + " 0 1";

        Board b;
        if (!b.loadFEN(fen)) continue;

        std::vector<std::string> moves;
        std::string mv;
        while (iss >> mv) {
            // On ignore les eventuels poids/commentaires : seuls les coups UCI nous interessent
            if (mv.size() >= 4 && mv[0] >= 'a' && mv[0] <= 'h' && mv[1] >= '1' && mv[1] <= '8')
                moves.push_back(mv);
        }
        if (moves.empty()) continue;

        g_book[b.hashKey] = moves;
        loaded++;
    }
    return loaded;
}

int loadOpeningBook(const std::string& path) {
    g_book.clear();
    std::ifstream f(path);
    if (!f) return 0;   // pas de livre : le moteur fonctionne normalement sans
    return loadFromStream(f);
}

int loadOpeningBookFromString(const std::string& content) {
    g_book.clear();
    std::istringstream f(content);
    return loadFromStream(f);
}

Move probeOpeningBook(Board& b) {
    Move none; none.from = -1;
    if (g_book.empty()) return none;

    auto it = g_book.find(b.hashKey);
    if (it == g_book.end()) return none;

    const std::vector<std::string>& candidates = it->second;
    if (candidates.empty()) return none;

    // Tirage aleatoire : evite de rejouer systematiquement la meme ligne.
    // On melange les candidats et on retient le premier qui s'avere legal, ce qui protege
    // contre un livre contenant une entree erronee.
    std::vector<size_t> order(candidates.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = i;
    std::shuffle(order.begin(), order.end(), g_rng);

    std::vector<Move> legal;
    generateLegalMoves(b, legal);

    for (size_t idx : order) {
        const std::string& want = candidates[idx];
        for (const Move& m : legal) {
            if (m.toUCI() == want) return m;
        }
    }
    return none;   // aucun coup du livre n'est legal ici : on laisse la recherche decider
}
