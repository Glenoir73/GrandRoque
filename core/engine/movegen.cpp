// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include "board.h"

static void addPawnMove(std::vector<Move>& moves, int from, int to, PieceType captured, bool promo, bool isEP = false, bool isDouble = false) {
    if (promo) {
        for (PieceType pt : { QUEEN, ROOK, BISHOP, KNIGHT }) {
            Move m; m.from = from; m.to = to; m.piece = PAWN; m.captured = captured; m.promotion = pt;
            moves.push_back(m);
        }
    } else {
        Move m; m.from = from; m.to = to; m.piece = PAWN; m.captured = captured;
        m.isEnPassant = isEP; m.isDoublePush = isDouble;
        moves.push_back(m);
    }
}

void generatePseudoMoves(const Board& b, std::vector<Move>& moves) {
    moves.clear();
    moves.reserve(64);
    Color us = b.sideToMove, them = Color(1 - us);
    Bitboard own = b.occupied[us], enemy = b.occupied[them];
    Bitboard empty = ~b.allOccupied;

    // ===== Pions =====
    {
        Bitboard pawns = b.pieces[us][PAWN];
        int forward = (us == WHITE) ? 8 : -8;
        int startRank = (us == WHITE) ? 1 : 6;
        int promoRank = (us == WHITE) ? 7 : 0;
        Bitboard bb = pawns;
        while (bb) {
            int from = popLSB(bb);
            int to = from + forward;
            if (to >= 0 && to < 64 && (empty & sqBB(to))) {
                bool promo = (rankOf(to) == promoRank);
                addPawnMove(moves, from, to, NO_PIECE, promo);
                if (rankOf(from) == startRank) {
                    int to2 = from + 2 * forward;
                    if (empty & sqBB(to2)) addPawnMove(moves, from, to2, NO_PIECE, false, false, true);
                }
            }
            Bitboard attacks = PAWN_ATTACKS[us][from] & enemy;
            while (attacks) {
                int to2 = popLSB(attacks);
                bool promo = (rankOf(to2) == promoRank);
                addPawnMove(moves, from, to2, b.pieceOn[to2], promo);
            }
            if (b.epSquare != -1 && (PAWN_ATTACKS[us][from] & sqBB(b.epSquare))) {
                addPawnMove(moves, from, b.epSquare, PAWN, false, true, false);
            }
        }
    }

    // ===== Cavaliers =====
    {
        Bitboard bb = b.pieces[us][KNIGHT];
        while (bb) {
            int from = popLSB(bb);
            Bitboard targets = KNIGHT_ATTACKS[from] & ~own;
            while (targets) {
                int to = popLSB(targets);
                Move m; m.from = from; m.to = to; m.piece = KNIGHT; m.captured = b.pieceOn[to];
                moves.push_back(m);
            }
        }
    }
    // ===== Fous =====
    {
        Bitboard bb = b.pieces[us][BISHOP];
        while (bb) {
            int from = popLSB(bb);
            Bitboard targets = bishopAttacks(from, b.allOccupied) & ~own;
            while (targets) {
                int to = popLSB(targets);
                Move m; m.from = from; m.to = to; m.piece = BISHOP; m.captured = b.pieceOn[to];
                moves.push_back(m);
            }
        }
    }
    // ===== Tours =====
    {
        Bitboard bb = b.pieces[us][ROOK];
        while (bb) {
            int from = popLSB(bb);
            Bitboard targets = rookAttacks(from, b.allOccupied) & ~own;
            while (targets) {
                int to = popLSB(targets);
                Move m; m.from = from; m.to = to; m.piece = ROOK; m.captured = b.pieceOn[to];
                moves.push_back(m);
            }
        }
    }
    // ===== Dames =====
    {
        Bitboard bb = b.pieces[us][QUEEN];
        while (bb) {
            int from = popLSB(bb);
            Bitboard targets = queenAttacks(from, b.allOccupied) & ~own;
            while (targets) {
                int to = popLSB(targets);
                Move m; m.from = from; m.to = to; m.piece = QUEEN; m.captured = b.pieceOn[to];
                moves.push_back(m);
            }
        }
    }
    // ===== Roi =====
    {
        Bitboard bb = b.pieces[us][KING];
        if (bb) {
            int from = bitScanForward(bb);
            Bitboard targets = KING_ATTACKS[from] & ~own;
            while (targets) {
                int to = popLSB(targets);
                Move m; m.from = from; m.to = to; m.piece = KING; m.captured = b.pieceOn[to];
                moves.push_back(m);
            }
            // Roque
            Color opp = them;
            if (b.chess960) {
                // Chess960 : roi et tour arrivent en g/c et f/d. Toutes les cases entre les quatre
                // (départs et arrivées) doivent être vides, sauf celles du roi et de cette tour ;
                // le roi ne doit être attaqué ni au départ ni sur son trajet. Un roi découvert
                // par le départ de la tour (attaque le long de la rangée) est rejeté ensuite par
                // le test de légalité (coup joué, roi en échec ?), comme tout coup pseudo-légal.
                const int rang = (us == WHITE) ? 0 : 7;
                for (int petit = 1; petit >= 0; petit--) {
                    const int bit = (us == WHITE) ? (petit ? CASTLE_WK : CASTLE_WQ) : (petit ? CASTLE_BK : CASTLE_BQ);
                    if (!(b.castlingRights & bit)) continue;
                    const int rf = b.tourRoque[indiceRoque(us, petit)];
                    if (!(b.pieces[us][ROOK] & sqBB(rf))) continue;
                    const int kt = square(petit ? 6 : 2, rang), rt = square(petit ? 5 : 3, rang);
                    const int bas = std::min(std::min(from, kt), std::min(rf, rt));
                    const int haut = std::max(std::max(from, kt), std::max(rf, rt));
                    Bitboard chemin = 0;
                    for (int sq = bas; sq <= haut; sq++) chemin |= sqBB(sq);
                    chemin &= ~(sqBB(from) | sqBB(rf));
                    if (b.allOccupied & chemin) continue;
                    bool sur = true;
                    for (int sq = std::min(from, kt); sq <= std::max(from, kt) && sur; sq++)
                        if (b.isSquareAttacked(sq, opp)) sur = false;
                    if (!sur) continue;
                    Move m; m.from = from; m.to = rf; m.piece = KING;
                    if (petit) m.isCastleKingside = true; else m.isCastleQueenside = true;
                    moves.push_back(m);
                }
            } else if (us == WHITE) {
                if ((b.castlingRights & CASTLE_WK) && !(b.allOccupied & (sqBB(square(5,0)) | sqBB(square(6,0))))) {
                    if (!b.isSquareAttacked(square(4,0), opp) && !b.isSquareAttacked(square(5,0), opp) && !b.isSquareAttacked(square(6,0), opp)) {
                        Move m; m.from = square(4,0); m.to = square(6,0); m.piece = KING; m.isCastleKingside = true;
                        moves.push_back(m);
                    }
                }
                if ((b.castlingRights & CASTLE_WQ) && !(b.allOccupied & (sqBB(square(1,0)) | sqBB(square(2,0)) | sqBB(square(3,0))))) {
                    if (!b.isSquareAttacked(square(4,0), opp) && !b.isSquareAttacked(square(3,0), opp) && !b.isSquareAttacked(square(2,0), opp)) {
                        Move m; m.from = square(4,0); m.to = square(2,0); m.piece = KING; m.isCastleQueenside = true;
                        moves.push_back(m);
                    }
                }
            } else {
                if ((b.castlingRights & CASTLE_BK) && !(b.allOccupied & (sqBB(square(5,7)) | sqBB(square(6,7))))) {
                    if (!b.isSquareAttacked(square(4,7), opp) && !b.isSquareAttacked(square(5,7), opp) && !b.isSquareAttacked(square(6,7), opp)) {
                        Move m; m.from = square(4,7); m.to = square(6,7); m.piece = KING; m.isCastleKingside = true;
                        moves.push_back(m);
                    }
                }
                if ((b.castlingRights & CASTLE_BQ) && !(b.allOccupied & (sqBB(square(1,7)) | sqBB(square(2,7)) | sqBB(square(3,7))))) {
                    if (!b.isSquareAttacked(square(4,7), opp) && !b.isSquareAttacked(square(3,7), opp) && !b.isSquareAttacked(square(2,7), opp)) {
                        Move m; m.from = square(4,7); m.to = square(2,7); m.piece = KING; m.isCastleQueenside = true;
                        moves.push_back(m);
                    }
                }
            }
        }
    }
}

void generateLegalMoves(Board& b, std::vector<Move>& legalMoves) {
    std::vector<Move> pseudo;
    generatePseudoMoves(b, pseudo);
    legalMoves.clear();
    Color us = b.sideToMove;
    for (const Move& m : pseudo) {
        Undo u;
        b.makeMove(m, u);
        if (!b.inCheck(us)) legalMoves.push_back(m);
        b.unmakeMove(m, u);
    }
}

uint64_t perft(Board& b, int depth) {
    if (depth == 0) return 1;
    std::vector<Move> moves;
    generateLegalMoves(b, moves);
    if (depth == 1) return moves.size();
    uint64_t nodes = 0;
    for (const Move& m : moves) {
        Undo u;
        b.makeMove(m, u);
        nodes += perft(b, depth - 1);
        b.unmakeMove(m, u);
    }
    return nodes;
}

void perftDivide(Board& b, int depth) {
    std::vector<Move> moves;
    generateLegalMoves(b, moves);
    uint64_t total = 0;
    for (const Move& m : moves) {
        Undo u;
        b.makeMove(m, u);
        uint64_t nodes = perft(b, depth - 1);
        b.unmakeMove(m, u);
        printf("%s: %llu\n", m.toUCI().c_str(), (unsigned long long)nodes);
        total += nodes;
    }
    printf("Total: %llu\n", (unsigned long long)total);
}

// Version "captures seulement" du generateur pseudo-legal.
void generatePseudoCaptures(const Board& b, std::vector<Move>& moves) {
    moves.clear();
    moves.reserve(16);
    Color us = b.sideToMove, them = Color(1 - us);
    Bitboard enemy = b.occupied[them];
    Bitboard empty = ~b.allOccupied;

    // ===== Pions : captures, prise en passant, et promotions (meme sans capture) =====
    {
        Bitboard pawns = b.pieces[us][PAWN];
        int forward = (us == WHITE) ? 8 : -8;
        int promoRank = (us == WHITE) ? 7 : 0;
        Bitboard bb = pawns;
        while (bb) {
            int from = popLSB(bb);
            // Avance simple UNIQUEMENT si elle promeut (une promotion change le materiel,
            // donc la quiescence doit l'examiner meme sans capture)
            int to = from + forward;
            if (to >= 0 && to < 64 && (empty & sqBB(to)) && rankOf(to) == promoRank)
                addPawnMove(moves, from, to, NO_PIECE, true);

            Bitboard attacks = PAWN_ATTACKS[us][from] & enemy;
            while (attacks) {
                int t = popLSB(attacks);
                addPawnMove(moves, from, t, b.pieceOn[t], rankOf(t) == promoRank);
            }
            if (b.epSquare != -1 && (PAWN_ATTACKS[us][from] & sqBB(b.epSquare)))
                addPawnMove(moves, from, b.epSquare, PAWN, false, true, false);
        }
    }

    // ===== Pieces : uniquement les cases occupees par l'adversaire =====
    auto addPieceCaptures = [&](PieceType pt, auto attackFn) {
        Bitboard bb = b.pieces[us][pt];
        while (bb) {
            int from = popLSB(bb);
            Bitboard targets = attackFn(from) & enemy;
            while (targets) {
                int to = popLSB(targets);
                Move m; m.from = from; m.to = to; m.piece = pt; m.captured = b.pieceOn[to];
                moves.push_back(m);
            }
        }
    };
    addPieceCaptures(KNIGHT, [&](int s) { return KNIGHT_ATTACKS[s]; });
    addPieceCaptures(BISHOP, [&](int s) { return bishopAttacks(s, b.allOccupied); });
    addPieceCaptures(ROOK,   [&](int s) { return rookAttacks(s, b.allOccupied); });
    addPieceCaptures(QUEEN,  [&](int s) { return queenAttacks(s, b.allOccupied); });
    addPieceCaptures(KING,   [&](int s) { return KING_ATTACKS[s]; });
}

void generateLegalCaptures(Board& b, std::vector<Move>& legalMoves) {
    std::vector<Move> pseudo;
    generatePseudoCaptures(b, pseudo);
    legalMoves.clear();
    Color us = b.sideToMove;
    for (const Move& m : pseudo) {
        Undo u;
        b.makeMove(m, u);
        if (!b.inCheck(us)) legalMoves.push_back(m);
        b.unmakeMove(m, u);
    }
}
