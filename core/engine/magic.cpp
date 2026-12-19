// SPDX-License-Identifier: GPL-3.0-or-later
// magic.cpp — Bitboards magiques pour les pieces glissantes (tour, fou, dame).
//
// PRINCIPE
// L'ancienne methode scannait chaque rayon case par case jusqu'a rencontrer un obstacle.
// Ici, on precalcule TOUTES les configurations d'obstacles possibles pour chaque case, et on
// stocke le resultat dans une table. Reste a transformer une configuration en index de table :
// c'est le role du "nombre magique".
//
// Pour une case donnee, seules quelques cases importent (celles sur ses rayons, hors bordures :
// une piece sur la bordure ne peut rien bloquer au-dela). On extrait ces bits avec un masque,
// puis :
//     index = (occupation_masquee * magique) >> (64 - nb_bits)
// Le nombre magique est choisi pour que cette operation produise un index different pour chaque
// configuration distincte (ou, a defaut, que les collisions donnent le meme resultat d'attaque).
//
// Les magiques sont des constantes (ci-dessous), trouvees une fois pour toutes par recherche
// aleatoire (graine fixe 0xD5F0E1B2A3C49687, nombres « creux » = ET de trois tirages). Les
// chercher a chaque lancement coutait l'essentiel des 0,2 s de demarrage (16 decembre 2026).
// Toutes les tables d'attaque tiennent dans UN tableau contigu (≈ 840 Ko), et rookAttacks /
// bishopAttacks sont en ligne (bitboard.h) : une indirection de moins a chaque appel.

#include "bitboard.h"
#include <cstdlib>

Magique g_magiquesTour[SQ_NB];
Magique g_magiquesFou[SQ_NB];

namespace {

// 102 400 entrees pour les tours, 5 248 pour les fous.
constexpr int TAILLE_TOUR = 102400, TAILLE_FOU = 5248;
Bitboard g_tableAttaques[TAILLE_TOUR + TAILLE_FOU];

constexpr Bitboard MAGIQUES_TOUR[SQ_NB] = {
    0x0880108000204000ULL, 0x4140200040001000ULL, 0xA1000A4211002000ULL, 0xC080048008001000ULL,
    0x2080080004000281ULL, 0x8100080201000400ULL, 0x1080008029001200ULL, 0x0200020400204081ULL,
    0x8000800020804000ULL, 0x4000401000402004ULL, 0x9891002001001048ULL, 0x0005002090010458ULL,
    0x0004802402804800ULL, 0x004A001044480200ULL, 0xE080808002000100ULL, 0x1012800680014100ULL,
    0x4040008020488000ULL, 0x00C0404000201000ULL, 0x4381010010402000ULL, 0x4200808008001000ULL,
    0x0084010100100800ULL, 0x800A008080040002ULL, 0x8120808002000100ULL, 0x5044020000408401ULL,
    0x1580004440002000ULL, 0x0021088D00204000ULL, 0x022522C200108206ULL, 0x1020080080801000ULL,
    0x0000100500080100ULL, 0x0002040080800200ULL, 0x4042040301000200ULL, 0x0020008200010044ULL,
    0xA800814009800120ULL, 0x0810084008402000ULL, 0xC000100086802002ULL, 0x2008000880801000ULL,
    0x2042000822000410ULL, 0x0422001004040020ULL, 0x0080800200800100ULL, 0x000008C0A2000304ULL,
    0x0240842440008008ULL, 0x00C8208201020048ULL, 0x0C01002000110040ULL, 0x4000200812020040ULL,
    0x10A0110008010004ULL, 0x0002001008020004ULL, 0x0000A82102040010ULL, 0x2000208044020001ULL,
    0x6180008040002080ULL, 0x04E0201440008080ULL, 0x0100500081600180ULL, 0x0020880081100280ULL,
    0x1043050010880100ULL, 0x000A040002008080ULL, 0x5106000801840200ULL, 0xC930004411008200ULL,
    0x020C402100108202ULL, 0x0102400101A18215ULL, 0x0010100820004101ULL, 0x0004210010000509ULL,
    0x0012011804201056ULL, 0x240A001001880402ULL, 0x00120058880C0102ULL, 0x0008140100408022ULL,
};

constexpr Bitboard MAGIQUES_FOU[SQ_NB] = {
    0x1140210400808104ULL, 0x0030304500418200ULL, 0x0042040040818020ULL, 0x1109040105000100ULL,
    0x684202104000A900ULL, 0x002904024080211AULL, 0x00410B08609C4203ULL, 0x4081040042021000ULL,
    0xE000400828010043ULL, 0x4400024808010048ULL, 0x000118080101A408ULL, 0x200090908A000102ULL,
    0xC400011040001000ULL, 0x0082420210040000ULL, 0x80200088C8201010ULL, 0x0402002208042D34ULL,
    0x0004401020020412ULL, 0x0002001004891400ULL, 0x080400208802800AULL, 0x001800208208C050ULL,
    0xA402100401040000ULL, 0x0480802040602001ULL, 0x8400580084100809ULL, 0x0000402106661010ULL,
    0x1820100508104108ULL, 0x2012200C1004C081ULL, 0x2010484010008200ULL, 0x0090040100440008ULL,
    0x4081004004004040ULL, 0x00010A020108090EULL, 0x0004042220420200ULL, 0x00848103102C0606ULL,
    0x0042101110400300ULL, 0x8102010400105082ULL, 0x1282092208040800ULL, 0x5080128081280200ULL,
    0x0004040400201010ULL, 0x0102044200030086ULL, 0x8008088400050150ULL, 0x0024008208202120ULL,
    0x94A81818248008A0ULL, 0x0022843028980E20ULL, 0x0420201050000804ULL, 0xC012406011020808ULL,
    0x22CC100200800811ULL, 0x0040100050802040ULL, 0x4008810102100402ULL, 0x01114104008C0100ULL,
    0x0024290C10040020ULL, 0x0008288424200100ULL, 0x0235010421040001ULL, 0x604002020A020048ULL,
    0x1040602002048004ULL, 0x022005203C010A00ULL, 0x20208401020400C0ULL, 0x0108080800484810ULL,
    0x0800210842104000ULL, 0x8000008208024200ULL, 0x0000082900880401ULL, 0x1009210010208800ULL,
    0x0800100413420200ULL, 0x3504008808100421ULL, 0x8504902105440A84ULL, 0x10042000810E0082ULL,
};

// Cases pertinentes pour une tour : ses rayons, PRIVES des bordures.
// Une piece sur la derniere case d'un rayon ne change rien : elle est capturable ou bloque,
// mais dans les deux cas l'attaque s'arrete la. Retirer les bordures divise la taille des
// tables par un facteur important.
Bitboard rookMask(int sq) {
    Bitboard m = 0;
    int f = fileOf(sq), r = rankOf(sq);
    for (int rr = r + 1; rr <= 6; rr++) m |= sqBB(square(f, rr));
    for (int rr = r - 1; rr >= 1; rr--) m |= sqBB(square(f, rr));
    for (int ff = f + 1; ff <= 6; ff++) m |= sqBB(square(ff, r));
    for (int ff = f - 1; ff >= 1; ff--) m |= sqBB(square(ff, r));
    return m;
}

Bitboard bishopMask(int sq) {
    Bitboard m = 0;
    int f = fileOf(sq), r = rankOf(sq);
    for (int ff = f + 1, rr = r + 1; ff <= 6 && rr <= 6; ff++, rr++) m |= sqBB(square(ff, rr));
    for (int ff = f - 1, rr = r + 1; ff >= 1 && rr <= 6; ff--, rr++) m |= sqBB(square(ff, rr));
    for (int ff = f + 1, rr = r - 1; ff <= 6 && rr >= 1; ff++, rr--) m |= sqBB(square(ff, rr));
    for (int ff = f - 1, rr = r - 1; ff >= 1 && rr >= 1; ff--, rr--) m |= sqBB(square(ff, rr));
    return m;
}

// Calcul direct des attaques (lent) : sert uniquement a remplir les tables au demarrage.
Bitboard slowRookAttacks(int sq, Bitboard occ) {
    Bitboard a = 0;
    int f = fileOf(sq), r = rankOf(sq);
    for (int rr = r + 1; rr <= 7; rr++) { a |= sqBB(square(f, rr)); if (occ & sqBB(square(f, rr))) break; }
    for (int rr = r - 1; rr >= 0; rr--) { a |= sqBB(square(f, rr)); if (occ & sqBB(square(f, rr))) break; }
    for (int ff = f + 1; ff <= 7; ff++) { a |= sqBB(square(ff, r)); if (occ & sqBB(square(ff, r))) break; }
    for (int ff = f - 1; ff >= 0; ff--) { a |= sqBB(square(ff, r)); if (occ & sqBB(square(ff, r))) break; }
    return a;
}

Bitboard slowBishopAttacks(int sq, Bitboard occ) {
    Bitboard a = 0;
    int f = fileOf(sq), r = rankOf(sq);
    for (int ff = f+1, rr = r+1; ff <= 7 && rr <= 7; ff++, rr++) { a |= sqBB(square(ff,rr)); if (occ & sqBB(square(ff,rr))) break; }
    for (int ff = f-1, rr = r+1; ff >= 0 && rr <= 7; ff--, rr++) { a |= sqBB(square(ff,rr)); if (occ & sqBB(square(ff,rr))) break; }
    for (int ff = f+1, rr = r-1; ff <= 7 && rr >= 0; ff++, rr--) { a |= sqBB(square(ff,rr)); if (occ & sqBB(square(ff,rr))) break; }
    for (int ff = f-1, rr = r-1; ff >= 0 && rr >= 0; ff--, rr--) { a |= sqBB(square(ff,rr)); if (occ & sqBB(square(ff,rr))) break; }
    return a;
}

// Enumere la n-ieme configuration d'obstacles possible pour un masque donne.
// Chaque bit de 'index' correspond a un bit du masque, dans l'ordre.
Bitboard indexToOccupancy(int index, Bitboard mask) {
    Bitboard result = 0;
    int bits = popCount(mask);
    for (int i = 0; i < bits; i++) {
        int sq = popLSB(mask);
        if (index & (1 << i)) result |= sqBB(sq);
    }
    return result;
}

// Remplit les tables d'une sorte de piece a partir de `debut` ; renvoie la fin. Verifie au
// passage chaque magique : une collision destructrice (impossible avec ces constantes) arrete
// le programme plutot que de produire de fausses attaques.
Bitboard* remplir(bool isRook, Bitboard* debut) {
    for (int sq = 0; sq < SQ_NB; sq++) {
        Magique& e = isRook ? g_magiquesTour[sq] : g_magiquesFou[sq];
        e.masque = isRook ? rookMask(sq) : bishopMask(sq);
        e.magique = isRook ? MAGIQUES_TOUR[sq] : MAGIQUES_FOU[sq];
        const int bits = popCount(e.masque);
        e.decalage = 64 - bits;
        e.attaques = debut;
        const int taille = 1 << bits;
        for (int i = 0; i < taille; i++) debut[i] = 0;
        for (int i = 0; i < taille; i++) {
            const Bitboard occ = indexToOccupancy(i, e.masque);
            const Bitboard att = isRook ? slowRookAttacks(sq, occ) : slowBishopAttacks(sq, occ);
            Bitboard& c = debut[(occ * e.magique) >> e.decalage];
            if (c && c != att) std::abort();
            c = att;
        }
        debut += taille;
    }
    return debut;
}

} // namespace

void initMagics() {
    Bitboard* fin = remplir(true, g_tableAttaques);
    fin = remplir(false, fin);
    if (fin != g_tableAttaques + TAILLE_TOUR + TAILLE_FOU) std::abort();
}
