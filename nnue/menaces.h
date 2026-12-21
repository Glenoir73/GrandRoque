// SPDX-License-Identifier: GPL-3.0-or-later
// menaces.h - Entrées « menaces » par pièce (essai du 20 décembre 2026), calcul identique à
// nnue/entrainement/src/menaces.rs (vérifié par verifier_menaces.sh).
//
// Chaque pièce autre qu'un roi a un état parmi 45 :
//   plus petit attaquant adverse : 0 aucun, 1 pion, 2 cavalier ou fou, 3 tour, 4 dame ou roi ;
//   meilleur défenseur de son camp : 0 aucun, 1 pion, 2 autre pièce (roi compris) ;
//   rapport de forces : 0 moins d'attaquants que de défenseurs, 1 autant, 2 plus ;
//   état = (attaquant × 3 + défenseur) × 3 + rapport.
// Attaques directes seulement, avec l'occupation réelle ; une pièce clouée à son roi n'attaque et
// ne défend que le long de la ligne du clouage. Une pièce clouée active aussi le bloc « clouée ».
#pragma once
#include "../core/engine/bitboard.h"
#include "../core/engine/board.h"
#include <algorithm>
#include <cstdint>

namespace menaces {

constexpr int ETATS = 45;
constexpr int BLOCS = ETATS + 1;   // 45 états puis le bloc « clouée »

struct EtatPiece { int couleur, type, sq, etat; bool clouee; };

// Lignes de clouage (même parcours que lignes_clouage de menaces.rs) : cases où la pièce de
// chaque case peut encore agir, ~0 si elle n'est pas clouée.
inline void lignesClouage(const Board& b, Bitboard ligne[64]) {
    for (int s = 0; s < 64; s++) ligne[s] = ~0ULL;
    static constexpr int DIR[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    for (int c = 0; c < 2; c++) {
        if (!b.pieces[c][KING]) continue;
        const int k = bitScanForward(b.pieces[c][KING]);
        for (int i = 0; i < 8; i++) {
            const bool diagonale = i >= 4;
            int r = k / 8, col = k % 8, bloqueur = -1;
            Bitboard masque = 0;
            for (;;) {
                r += DIR[i][0]; col += DIR[i][1];
                if (r < 0 || r > 7 || col < 0 || col > 7) break;
                const int s = r * 8 + col;
                masque |= 1ULL << s;
                if (b.pieceOn[s] == NO_PIECE) continue;
                const int pc = b.colorOn[s], pt = b.pieceOn[s];
                if (bloqueur < 0) { if (pc == c) { bloqueur = s; continue; } break; }
                const bool glisse = pt == QUEEN || (diagonale && pt == BISHOP) || (!diagonale && pt == ROOK);
                if (pc != c && glisse) ligne[bloqueur] = masque;
                break;
            }
        }
    }
}

inline Bitboard attaques(int type, int couleur, int sq, Bitboard occ) {
    switch (type) {
        case PAWN:   return PAWN_ATTACKS[couleur][sq];
        case KNIGHT: return KNIGHT_ATTACKS[sq];
        case BISHOP: return bishopAttacks(sq, occ);
        case ROOK:   return rookAttacks(sq, occ);
        case QUEEN:  return queenAttacks(sq, occ);
        default:     return KING_ATTACKS[sq];
    }
}

// Remplit `out` (au plus 30 pièces) et renvoie leur nombre.
inline int etats(const Board& b, EtatPiece* out) {
    static constexpr uint8_t CLASSE[6] = {1, 2, 2, 3, 4, 4};
    uint8_t nombre[2][64] = {}, classe[2][64];
    std::fill(&classe[0][0], &classe[0][0] + 128, 9);
    const Bitboard occ = b.allOccupied;
    Bitboard ligne[64];
    lignesClouage(b, ligne);
    for (int c = 0; c < 2; c++)
        for (int t = 0; t < 6; t++) {
            Bitboard p = b.pieces[c][t];
            while (p) {
                const int sq = popLSB(p);
                Bitboard a = attaques(t, c, sq, occ) & ligne[sq];
                while (a) {
                    const int s = popLSB(a);
                    nombre[c][s]++;
                    classe[c][s] = std::min(classe[c][s], CLASSE[t]);
                }
            }
        }
    int n = 0;
    for (int c = 0; c < 2; c++)
        for (int t = 0; t < KING; t++) {
            Bitboard p = b.pieces[c][t];
            while (p) {
                const int sq = popLSB(p), e = 1 - c;
                const int na = nombre[e][sq], nd = nombre[c][sq];
                const int att = na > 0 ? classe[e][sq] : 0;
                const int def = nd == 0 ? 0 : (classe[c][sq] == 1 ? 1 : 2);
                const int rap = na < nd ? 0 : (na == nd ? 1 : 2);
                out[n++] = {c, t, sq, (att * 3 + def) * 3 + rap, ligne[sq] != ~0ULL};
            }
        }
    return n;
}

}  // namespace menaces
