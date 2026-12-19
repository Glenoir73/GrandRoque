// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "bitboard.h"
#include <vector>
#include <string>

// Droits de roque, encodés en bits
constexpr int CASTLE_WK = 1;
constexpr int CASTLE_WQ = 2;
constexpr int CASTLE_BK = 4;
constexpr int CASTLE_BQ = 8;

// Chess960 (Fischer Random) : le roque est codé « le roi prend sa tour » (to = case de départ de
// la tour), comme en UCI avec UCI_Chess960 : en 960, le roi peut aller de b1 en c1 par un coup
// simple OU par le grand roque, il faut les distinguer. Aux échecs classiques (chess960 faux),
// le roque reste codé par la case d'arrivée du roi (e1g1), comme avant. Dans les deux cas, roi
// et tour arrivent en g/c et f/d ; la tour part de tourRoque[] (h1/a1/h8/a8 aux échecs classiques).

struct Move {
    int from = -1, to = -1;
    PieceType piece = NO_PIECE;
    PieceType captured = NO_PIECE;
    PieceType promotion = NO_PIECE;
    bool isEnPassant = false;
    bool isCastleKingside = false;
    bool isCastleQueenside = false;
    bool isDoublePush = false;

    std::string toUCI() const;
};

struct Undo {
    PieceType captured = NO_PIECE;
    int capturedSquare = -1;
    int prevEpSquare = -1;
    int prevCastlingRights = 0;
    int prevHalfmoveClock = 0;
    uint64_t prevHashKey = 0;
};

// Lien entre un plateau et la pile d'accumulateurs NNUE du fil de recherche qui l'explore (voir
// nnue.h). Il n'est JAMAIS recopié : une copie du plateau (interface, autre fil) n'est pas
// suivie, et ses coups ne touchent pas à la pile du fil.
struct LienNnue {
    void* pile = nullptr;
    LienNnue() = default;
    LienNnue(const LienNnue&) {}
    LienNnue& operator=(const LienNnue&) { return *this; }
};

// Indice de tourRoque[] d'un roque : 0 WK, 1 WQ, 2 BK, 3 BQ.
inline int indiceRoque(int couleur, bool petit) { return (couleur == 0 ? 0 : 2) + (petit ? 0 : 1); }

struct Board {
    Bitboard pieces[COLOR_NB][PIECE_NB];
    Bitboard occupied[COLOR_NB];
    Bitboard allOccupied;
    Color sideToMove;
    int epSquare;           // case de prise en passant possible, -1 si aucune
    int castlingRights;     // combinaison de CASTLE_WK/WQ/BK/BQ
    // Case de départ de la tour de chaque roque (indices : 0 WK, 1 WQ, 2 BK, 3 BQ), fixée par la
    // position de départ (FEN) et constante pendant la partie.
    int8_t tourRoque[4] = {7, 0, 63, 56};
    bool chess960 = false;  // roques codés « le roi prend sa tour » (voir plus haut)
    int halfmoveClock;
    int fullmoveNumber;

    PieceType pieceOn[SQ_NB];
    Color colorOn[SQ_NB];
    uint64_t hashKey;
    LienNnue nnue;          // pile NNUE du fil de recherche qui explore ce plateau

    void setStartPos();
    void updateOccupancy();
    void clear();

    bool isSquareAttacked(int sq, Color byColor) const;
    // Bitboard de TOUTES les pieces (des deux camps) attaquant une case, pour une occupation donnee.
    // 'occ' est passe explicitement car SEE retire les pieces au fur et a mesure des echanges.
    Bitboard attackersTo(int sq, Bitboard occ) const;
    // Static Exchange Evaluation : valeur materielle nette (en centipions) de la sequence
    // d'echanges complete sur la case d'arrivee du coup. Negatif = capture perdante.
    int see(const Move& m) const;
    bool inCheck(Color c) const;
    // Pieces du camp c clouees sur leur roi : seules entre le roi et une piece glissante adverse.
    // Un coup qui n'est ni un coup de roi, ni une prise en passant, ni le deplacement d'une piece
    // clouee ne peut pas laisser le roi en echec (hors echec) : la recherche s'epargne alors le
    // test d'echec apres l'avoir joue.
    Bitboard clouees(Color c) const;

    void makeMove(const Move& m, Undo& undo);
    void unmakeMove(const Move& m, const Undo& undo);

    struct NullUndo { int prevEpSquare; };
    void makeNullMove(NullUndo& undo);
    void unmakeNullMove(const NullUndo& undo);

    void print() const;
    bool loadFEN(const std::string& fen);
    // Ecrit la position en FEN. Pendant exact de loadFEN : l'un doit annuler l'autre, et
    // core/tests/test_fen.cpp le verifie sur un aller-retour. Sert a l'adaptateur UCI, aux
    // messages de diagnostic, et a tout banc d'essai qui veut comparer deux positions sans
    // comparer des bitboards a la main.
    std::string toFEN() const;
};

// Génère tous les coups PSEUDO-légaux (ne vérifie pas si le roi propre reste en échec)
void generatePseudoMoves(const Board& b, std::vector<Move>& moves);

// Génère tous les coups LÉGAUX (filtre les coups pseudo-légaux via make/unmake + détection d'échec)
void generateLegalMoves(Board& b, std::vector<Move>& moves);

// Genere UNIQUEMENT les captures et promotions, directement en version legale.
// Pourquoi une fonction dediee ? La quiescence n'explore que ces coups-la. Passer par
// generateLegalMoves() obligeait a generer TOUS les coups, chacun valide par un make/unmake
// coûteux, pour n'en garder que quelques-uns. Ici on ne genere et ne valide que l'utile.
void generateLegalCaptures(Board& b, std::vector<Move>& moves);

// Captures et promotions PSEUDO-legales : la recherche verifie la legalite au moment de jouer
// le coup (un coup jamais essaye, parce qu'une coupure est survenue avant, n'a pas a l'etre).
void generatePseudoCaptures(const Board& b, std::vector<Move>& moves);

uint64_t perft(Board& b, int depth);
void perftDivide(Board& b, int depth);

// ===== Hachage de Zobrist =====
extern uint64_t ZOBRIST_PIECE[COLOR_NB][PIECE_NB][SQ_NB];
extern uint64_t ZOBRIST_SIDE;
extern uint64_t ZOBRIST_CASTLE[4];
extern uint64_t ZOBRIST_EP_FILE[8];
void initZobrist();
uint64_t computeHashFromScratch(const Board& b);
