// SPDX-License-Identifier: GPL-3.0-or-later
#include "bitboard.h"
#include <cstring>

Bitboard KNIGHT_ATTACKS[SQ_NB];
Bitboard KING_ATTACKS[SQ_NB];
Bitboard PAWN_ATTACKS[COLOR_NB][SQ_NB];
Bitboard RAYS[8][SQ_NB];

// Directions (dfile, drank) pour chaque rayon, dans le même ordre que l'énumération ci-dessus.
static const int RAY_DF[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
static const int RAY_DR[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };

void initAttackTables() {
    for (int sq = 0; sq < 64; sq++) {
        int f = fileOf(sq), r = rankOf(sq);

        // Cavalier
        Bitboard n = 0;
        static const int KF[8] = { 1, 2, 2, 1, -1, -2, -2, -1 };
        static const int KR[8] = { 2, 1, -1, -2, -2, -1, 1, 2 };
        for (int i = 0; i < 8; i++) {
            int nf = f + KF[i], nr = r + KR[i];
            if (onBoard(nf, nr)) n |= sqBB(square(nf, nr));
        }
        KNIGHT_ATTACKS[sq] = n;

        // Roi
        Bitboard k = 0;
        for (int df = -1; df <= 1; df++) for (int dr = -1; dr <= 1; dr++) {
            if (df == 0 && dr == 0) continue;
            int nf = f + df, nr = r + dr;
            if (onBoard(nf, nr)) k |= sqBB(square(nf, nr));
        }
        KING_ATTACKS[sq] = k;

        // Pions (attaques diagonales uniquement ; les avances sont gérées séparément dans movegen)
        Bitboard wp = 0, bp = 0;
        if (onBoard(f - 1, r + 1)) wp |= sqBB(square(f - 1, r + 1));
        if (onBoard(f + 1, r + 1)) wp |= sqBB(square(f + 1, r + 1));
        if (onBoard(f - 1, r - 1)) bp |= sqBB(square(f - 1, r - 1));
        if (onBoard(f + 1, r - 1)) bp |= sqBB(square(f + 1, r - 1));
        PAWN_ATTACKS[WHITE][sq] = wp;
        PAWN_ATTACKS[BLACK][sq] = bp;

        // Rayons de glissement (8 directions), sans inclure la case de départ
        for (int dir = 0; dir < 8; dir++) {
            Bitboard ray = 0;
            int nf = f + RAY_DF[dir], nr = r + RAY_DR[dir];
            while (onBoard(nf, nr)) {
                ray |= sqBB(square(nf, nr));
                nf += RAY_DF[dir];
                nr += RAY_DR[dir];
            }
            RAYS[dir][sq] = ray;
        }
    }
    initMagics();   // tables magiques pour tour/fou/dame
}

std::string squareName(int sq) {
    std::string s;
    s += char('a' + fileOf(sq));
    s += char('1' + rankOf(sq));
    return s;
}

void printBitboard(Bitboard b) {
    for (int r = 7; r >= 0; r--) {
        for (int f = 0; f < 8; f++) {
            printf("%c ", (b & sqBB(square(f, r))) ? '1' : '.');
        }
        printf("\n");
    }
    printf("\n");
}
