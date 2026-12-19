// SPDX-License-Identifier: GPL-3.0-or-later
// Tables de finales Syzygy : liaison entre GrandRoque et Fathom (voir syzygy.h).
// Fichier compilé seulement par les cibles qui définissent GRANDROQUE_SYZYGY, avec
// fathom/fathom.cpp (la bibliothèque elle-même, compilée à part : ses noms Color, WHITE…
// entreraient en conflit avec ceux du moteur).
#ifdef GRANDROQUE_SYZYGY

#include "syzygy.h"
#include "fathom/tbprobe.h"

#include <algorithm>
#include <climits>
#include <mutex>

namespace syzygy {

static std::mutex g_verrou;    // tb_init n'est pas multi-fil
static int g_max = 0;

int initialiser(const std::string& chemin) {
    std::lock_guard<std::mutex> garde(g_verrou);
    if (chemin.empty() || chemin == "<empty>") {
        tb_free();
        g_max = 0;
        return 0;
    }
    g_max = tb_init(chemin.c_str()) ? (int)TB_LARGEST : 0;
    return g_max;
}

int piecesMax() { return g_max; }

// Les cases de Fathom sont celles de GrandRoque (a1 = 0 … h8 = 63, rangée × 8 + colonne).
static inline bool parametres(const Board& b, uint64_t& blancs, uint64_t& noirs) {
    if (g_max == 0 || b.castlingRights != 0) return false;
    if (popCount(b.allOccupied) > g_max) return false;
    blancs = b.occupied[WHITE];
    noirs = b.occupied[BLACK];
    return true;
}
#define TYPES(b) \
    (b).pieces[WHITE][KING] | (b).pieces[BLACK][KING], (b).pieces[WHITE][QUEEN] | (b).pieces[BLACK][QUEEN], \
    (b).pieces[WHITE][ROOK] | (b).pieces[BLACK][ROOK], (b).pieces[WHITE][BISHOP] | (b).pieces[BLACK][BISHOP], \
    (b).pieces[WHITE][KNIGHT] | (b).pieces[BLACK][KNIGHT], (b).pieces[WHITE][PAWN] | (b).pieces[BLACK][PAWN]

static inline int versWdl(unsigned r) {   // TB_LOSS … TB_WIN (0 … 4) → −2 … 2
    return (int)r - 2;
}

bool sonderWdl(const Board& b, int& wdl) {
    uint64_t blancs, noirs;
    if (b.halfmoveClock != 0 || !parametres(b, blancs, noirs)) return false;
    const unsigned r = tb_probe_wdl(blancs, noirs, TYPES(b), 0, 0,
                                    b.epSquare >= 0 ? (unsigned)b.epSquare : 0, b.sideToMove == WHITE);
    if (r == TB_RESULT_FAILED) return false;
    wdl = versWdl(r);
    return true;
}

bool filtrerRacine(const Board& b, std::vector<Move>& coups, int& wdl) {
    uint64_t blancs, noirs;
    if (coups.empty() || !parametres(b, blancs, noirs)) return false;
    static unsigned resultats[TB_MAX_MOVES];
    std::lock_guard<std::mutex> garde(g_verrou);
    const unsigned r = tb_probe_root(blancs, noirs, TYPES(b), (unsigned)b.halfmoveClock, 0,
                                     b.epSquare >= 0 ? (unsigned)b.epSquare : 0, b.sideToMove == WHITE,
                                     resultats);
    if (r == TB_RESULT_FAILED || r == TB_RESULT_CHECKMATE || r == TB_RESULT_STALEMATE) return false;

    // Note de chaque coup légal de GrandRoque, retrouvée dans la liste de Fathom
    struct Note { int wdl = INT_MIN; int dtz = 0; };
    std::vector<Note> notes(coups.size());
    int meilleur = INT_MIN;
    for (int i = 0; resultats[i] != TB_RESULT_FAILED; i++) {
        const unsigned x = resultats[i];
        const int de = (int)TB_GET_FROM(x), vers = (int)TB_GET_TO(x);
        const unsigned promo = TB_GET_PROMOTES(x);
        const PieceType p = promo == TB_PROMOTES_QUEEN ? QUEEN : promo == TB_PROMOTES_ROOK ? ROOK
                          : promo == TB_PROMOTES_BISHOP ? BISHOP : promo == TB_PROMOTES_KNIGHT ? KNIGHT : NO_PIECE;
        for (size_t k = 0; k < coups.size(); k++) {
            if (coups[k].from == de && coups[k].to == vers && coups[k].promotion == p) {
                notes[k] = {versWdl(TB_GET_WDL(x)), (int)TB_GET_DTZ(x)};
                meilleur = std::max(meilleur, notes[k].wdl);
                break;
            }
        }
    }
    if (meilleur == INT_MIN) return false;

    // Les coups qui gardent le meilleur résultat ; s'ils gagnent, le plus court chemin vers le
    // prochain coup de pion ou prise (on progresse) ; s'ils perdent, le plus long (on résiste).
    int dtzVise = meilleur > 0 ? INT_MAX : INT_MIN;
    for (const Note& n : notes) {
        if (n.wdl != meilleur) continue;
        if (meilleur > 0) dtzVise = std::min(dtzVise, n.dtz);
        else if (meilleur < 0) dtzVise = std::max(dtzVise, n.dtz);
    }
    std::vector<Move> gardes;
    for (size_t k = 0; k < coups.size(); k++)
        if (notes[k].wdl == meilleur && (meilleur == 0 || notes[k].dtz == dtzVise)) gardes.push_back(coups[k]);
    if (gardes.empty()) return false;
    coups.swap(gardes);
    wdl = meilleur;
    return true;
}

} // namespace syzygy

#undef TYPES

#endif
