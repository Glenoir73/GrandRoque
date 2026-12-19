// SPDX-License-Identifier: GPL-3.0-or-later
#include "board.h"
#include <random>

uint64_t ZOBRIST_PIECE[COLOR_NB][PIECE_NB][SQ_NB];
uint64_t ZOBRIST_SIDE;
uint64_t ZOBRIST_CASTLE[4];
uint64_t ZOBRIST_EP_FILE[8];

void initZobrist() {
    std::mt19937_64 rng(0x9E3779B97F4A7C15ULL); // graine fixe : reproductible entre les executions
    for (int c = 0; c < COLOR_NB; c++)
        for (int pt = 0; pt < PIECE_NB; pt++)
            for (int sq = 0; sq < SQ_NB; sq++)
                ZOBRIST_PIECE[c][pt][sq] = rng();
    ZOBRIST_SIDE = rng();
    for (int i = 0; i < 4; i++) ZOBRIST_CASTLE[i] = rng();
    for (int i = 0; i < 8; i++) ZOBRIST_EP_FILE[i] = rng();
}

uint64_t computeHashFromScratch(const Board& b) {
    uint64_t h = 0;
    for (int c = 0; c < COLOR_NB; c++) {
        for (int pt = 0; pt < PIECE_NB; pt++) {
            Bitboard bb = b.pieces[c][pt];
            while (bb) {
                int sq = popLSB(bb);
                h ^= ZOBRIST_PIECE[c][pt][sq];
            }
        }
    }
    if (b.sideToMove == BLACK) h ^= ZOBRIST_SIDE;
    if (b.castlingRights & CASTLE_WK) h ^= ZOBRIST_CASTLE[0];
    if (b.castlingRights & CASTLE_WQ) h ^= ZOBRIST_CASTLE[1];
    if (b.castlingRights & CASTLE_BK) h ^= ZOBRIST_CASTLE[2];
    if (b.castlingRights & CASTLE_BQ) h ^= ZOBRIST_CASTLE[3];
    if (b.epSquare != -1) h ^= ZOBRIST_EP_FILE[fileOf(b.epSquare)];
    return h;
}
