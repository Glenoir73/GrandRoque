// SPDX-License-Identifier: GPL-3.0-or-later
// bitboard.h — Représentation du plateau en bitboards (64 bits, un par case) et tables d'attaque.
// Convention d'indexation : LERF (Little-Endian Rank-File) : a1=0, b1=1, ..., h1=7, a2=8, ..., h8=63.
#pragma once
#include <cstdint>
#include <string>
#include <cstdio>

using Bitboard = uint64_t;

enum Color { WHITE = 0, BLACK = 1, COLOR_NB = 2 };
enum PieceType { PAWN = 0, KNIGHT = 1, BISHOP = 2, ROOK = 3, QUEEN = 4, KING = 5, PIECE_NB = 6, NO_PIECE = 6 };

constexpr int SQ_NB = 64;

inline int fileOf(int sq) { return sq & 7; }
inline int rankOf(int sq) { return sq >> 3; }
inline int square(int file, int rank) { return rank * 8 + file; }
inline bool onBoard(int file, int rank) { return file >= 0 && file < 8 && rank >= 0 && rank < 8; }

inline Bitboard sqBB(int sq) { return 1ULL << sq; }

// Comptage de bits : les trois operations les plus sollicitees du moteur (des dizaines de millions
// d'appels par seconde). Il faut donc l'instruction materielle, pas une boucle. GCC et Clang
// l'exposent via __builtin_*, MSVC via <intrin.h> sous d'autres noms : d'ou cette bifurcation,
// seul point du moteur qui n'etait pas compilable tel quel avec Visual Studio.
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
// _BitScanForward64 et _BitScanReverse64 existent aussi bien sur x64 que sur ARM64.
inline int bitScanForward(Bitboard b) { unsigned long i; _BitScanForward64(&i, b); return (int)i; }
inline int bitScanReverse(Bitboard b) { unsigned long i; _BitScanReverse64(&i, b); return (int)i; }

#if defined(_M_X64) || defined(_M_IX86)
inline int popCount(Bitboard b) { return (int)__popcnt64(b); }
#elif !defined(ECHECS_POPCOUNT_PORTABLE)
// ARM64 : __popcnt64 est un intrinseque PROPRE A x86 et n'existe pas ici — c'est le seul
// point du moteur qui bloquait la compilation pour Windows on ARM. _CountOneBits64 est son
// equivalent MSVC cote ARM, compile en CNT suivi d'un ADDV sur registre NEON.
//
// Si votre edition de MSVC ne le fournissait pas, compiler avec ECHECS_POPCOUNT_PORTABLE
// defini : la version portable ci-dessous prend le relais, au prix de quelques pourcents de
// vitesse de recherche.
inline int popCount(Bitboard b) { return (int)_CountOneBits64(b); }
#else
// Comptage portable, sans aucun intrinseque : addition par paquets de bits (SWAR). Plus lent
// que l'instruction materielle, mais compilable partout — filet de secours, pas defaut.
inline int popCount(Bitboard b) {
    b = b - ((b >> 1) & 0x5555555555555555ULL);
    b = (b & 0x3333333333333333ULL) + ((b >> 2) & 0x3333333333333333ULL);
    b = (b + (b >> 4)) & 0x0f0f0f0f0f0f0f0fULL;
    return (int)((b * 0x0101010101010101ULL) >> 56);
}
#endif

#else
inline int bitScanForward(Bitboard b) { return __builtin_ctzll(b); }
inline int bitScanReverse(Bitboard b) { return 63 - __builtin_clzll(b); }
inline int popCount(Bitboard b) { return __builtin_popcountll(b); }
#endif
inline int popLSB(Bitboard& b) { int sq = bitScanForward(b); b &= b - 1; return sq; }

constexpr Bitboard FILE_A = 0x0101010101010101ULL;
constexpr Bitboard FILE_H = 0x8080808080808080ULL;
constexpr Bitboard RANK_1 = 0x00000000000000FFULL;
constexpr Bitboard RANK_8 = 0xFF00000000000000ULL;
constexpr Bitboard RANK_2 = RANK_1 << 8;
constexpr Bitboard RANK_4 = RANK_1 << 24;
constexpr Bitboard RANK_5 = RANK_1 << 32;
constexpr Bitboard RANK_7 = RANK_1 << 48;

// ===== Tables d'attaque précalculées (remplies une fois au démarrage) =====
extern Bitboard KNIGHT_ATTACKS[SQ_NB];
extern Bitboard KING_ATTACKS[SQ_NB];
extern Bitboard PAWN_ATTACKS[COLOR_NB][SQ_NB];

// Rayons de glissement dans les 8 directions, depuis chaque case (sans inclure la case de départ).
// Ordre : 0=Nord 1=Sud 2=Est 3=Ouest 4=NE 5=NO 6=SE 7=SO
extern Bitboard RAYS[8][SQ_NB];

void initAttackTables();

// Initialise les tables magiques pour les pieces glissantes. Appele par initAttackTables().
void initMagics();

// Une entree par case : attaques = table[((occ & masque) * magique) >> decalage] (magic.cpp).
struct Magique {
    Bitboard masque;           // cases pertinentes (rayons sans les bordures)
    Bitboard magique;          // multiplicateur
    const Bitboard* attaques;  // debut de la table de la case, dans un tableau commun
    int decalage;              // 64 - nombre de bits pertinents
};
extern Magique g_magiquesTour[SQ_NB];
extern Magique g_magiquesFou[SQ_NB];

inline Bitboard rookAttacks(int sq, Bitboard occupied) {
    const Magique& e = g_magiquesTour[sq];
    return e.attaques[((occupied & e.masque) * e.magique) >> e.decalage];
}
inline Bitboard bishopAttacks(int sq, Bitboard occupied) {
    const Magique& e = g_magiquesFou[sq];
    return e.attaques[((occupied & e.masque) * e.magique) >> e.decalage];
}
inline Bitboard queenAttacks(int sq, Bitboard occupied) { return rookAttacks(sq, occupied) | bishopAttacks(sq, occupied); }

std::string squareName(int sq);
void printBitboard(Bitboard b);
