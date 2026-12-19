// SPDX-License-Identifier: GPL-3.0-or-later
#include "board.h"
#include "nnue.h"
#include <string>
#include <cstring>
#include <algorithm>

std::string Move::toUCI() const {
    std::string s = squareName(from) + squareName(to);
    if (promotion != NO_PIECE) {
        const char letters[] = { 'p','n','b','r','q','k' };
        s += letters[promotion];
    }
    return s;
}

std::string Board::toFEN() const {
    static const char LETTRES[2][6] = { { 'P','N','B','R','Q','K' },
                                        { 'p','n','b','r','q','k' } };
    std::string fen;

    // Les rangees s'ecrivent de la 8 vers la 1, et une rangee de FEN va de la colonne a vers
    // la h. La rangee d'echecs 8 correspond a l'indice interne 7 : la convention du moteur
    // place la rangee 1 en bas, comme les bitboards.
    for (int rang = 7; rang >= 0; rang--) {
        int vides = 0;
        for (int colonne = 0; colonne < 8; colonne++) {
            const int sq = square(colonne, rang);
            if (pieceOn[sq] == NO_PIECE) { vides++; continue; }
            if (vides) { fen += std::to_string(vides); vides = 0; }
            fen += LETTRES[colorOn[sq]][pieceOn[sq]];
        }
        if (vides) fen += std::to_string(vides);
        if (rang > 0) fen += '/';
    }

    fen += (sideToMove == WHITE) ? " w " : " b ";

    // Chess960 : lettres de colonne des tours (Shredder-FEN), sans ambiguïté ; sinon KQkq.
    std::string droits;
    const char KQ[4] = {'K', 'Q', 'k', 'q'};
    const int BITS[4] = {CASTLE_WK, CASTLE_WQ, CASTLE_BK, CASTLE_BQ};
    for (int k = 0; k < 4; k++) {
        if (!(castlingRights & BITS[k])) continue;
        droits += chess960 ? (char)((k < 2 ? 'A' : 'a') + fileOf(tourRoque[k])) : KQ[k];
    }
    fen += droits.empty() ? "-" : droits;

    fen += ' ';
    fen += (epSquare >= 0) ? squareName(epSquare) : "-";

    fen += ' ' + std::to_string(halfmoveClock);
    fen += ' ' + std::to_string(fullmoveNumber);
    return fen;
}

void Board::clear() {
    for (int c = 0; c < COLOR_NB; c++) for (int pt = 0; pt < PIECE_NB; pt++) pieces[c][pt] = 0;
    occupied[WHITE] = occupied[BLACK] = allOccupied = 0;
    for (int sq = 0; sq < 64; sq++) pieceOn[sq] = NO_PIECE;
}

void Board::updateOccupancy() {
    occupied[WHITE] = occupied[BLACK] = 0;
    for (int pt = 0; pt < PIECE_NB; pt++) { occupied[WHITE] |= pieces[WHITE][pt]; occupied[BLACK] |= pieces[BLACK][pt]; }
    allOccupied = occupied[WHITE] | occupied[BLACK];
}

void Board::setStartPos() {
    clear();
    pieces[WHITE][PAWN] = RANK_2;
    pieces[WHITE][ROOK] = sqBB(square(0, 0)) | sqBB(square(7, 0));
    pieces[WHITE][KNIGHT] = sqBB(square(1, 0)) | sqBB(square(6, 0));
    pieces[WHITE][BISHOP] = sqBB(square(2, 0)) | sqBB(square(5, 0));
    pieces[WHITE][QUEEN] = sqBB(square(3, 0));
    pieces[WHITE][KING] = sqBB(square(4, 0));

    pieces[BLACK][PAWN] = RANK_7;
    pieces[BLACK][ROOK] = sqBB(square(0, 7)) | sqBB(square(7, 7));
    pieces[BLACK][KNIGHT] = sqBB(square(1, 7)) | sqBB(square(6, 7));
    pieces[BLACK][BISHOP] = sqBB(square(2, 7)) | sqBB(square(5, 7));
    pieces[BLACK][QUEEN] = sqBB(square(3, 7));
    pieces[BLACK][KING] = sqBB(square(4, 7));

    sideToMove = WHITE;
    epSquare = -1;
    castlingRights = CASTLE_WK | CASTLE_WQ | CASTLE_BK | CASTLE_BQ;
    tourRoque[0] = 7; tourRoque[1] = 0; tourRoque[2] = 63; tourRoque[3] = 56;
    chess960 = false;
    halfmoveClock = 0;
    fullmoveNumber = 1;

    for (int sq = 0; sq < 64; sq++) pieceOn[sq] = NO_PIECE;
    for (int c = 0; c < COLOR_NB; c++) for (int pt = 0; pt < PIECE_NB; pt++) {
        Bitboard bb = pieces[c][pt];
        while (bb) { int sq = popLSB(bb); pieceOn[sq] = (PieceType)pt; colorOn[sq] = (Color)c; }
    }
    updateOccupancy();
    hashKey = computeHashFromScratch(*this);
}

bool Board::isSquareAttacked(int sq, Color byColor) const {
    if (PAWN_ATTACKS[1 - byColor][sq] & pieces[byColor][PAWN]) return true;
    if (KNIGHT_ATTACKS[sq] & pieces[byColor][KNIGHT]) return true;
    if (KING_ATTACKS[sq] & pieces[byColor][KING]) return true;
    Bitboard rq = pieces[byColor][ROOK] | pieces[byColor][QUEEN];
    if (rookAttacks(sq, allOccupied) & rq) return true;
    Bitboard bq = pieces[byColor][BISHOP] | pieces[byColor][QUEEN];
    if (bishopAttacks(sq, allOccupied) & bq) return true;
    return false;
}

bool Board::inCheck(Color c) const {
    Bitboard kingBB = pieces[c][KING];
    if (!kingBB) return false;
    return isSquareAttacked(bitScanForward(kingBB), Color(1 - c));
}

Bitboard Board::clouees(Color c) const {
    const Bitboard roiBB = pieces[c][KING];
    if (!roiBB) return 0;
    const int roi = bitScanForward(roiBB);
    const Color eux = Color(1 - c);
    const Bitboard nous = occupied[c];
    Bitboard res = 0;
    // Rayons du roi ; nos pieces touchees en premier sont les candidates. En les retirant, une
    // piece glissante adverse nouvellement visible les cloue. L'intersection des attaques du roi
    // et de celles du cloueur (occupation reelle) est exactement la case entre les deux.
    const Bitboard tour = rookAttacks(roi, allOccupied);
    Bitboard x = rookAttacks(roi, allOccupied ^ (tour & nous)) & ~tour
               & (pieces[eux][ROOK] | pieces[eux][QUEEN]);
    while (x) res |= rookAttacks(popLSB(x), allOccupied) & tour & nous;
    const Bitboard fou = bishopAttacks(roi, allOccupied);
    x = bishopAttacks(roi, allOccupied ^ (fou & nous)) & ~fou & (pieces[eux][BISHOP] | pieces[eux][QUEEN]);
    while (x) res |= bishopAttacks(popLSB(x), allOccupied) & fou & nous;
    return res;
}

void Board::makeMove(const Move& m, Undo& undo) {
    undo.captured = m.captured;
    undo.prevEpSquare = epSquare;
    undo.prevCastlingRights = castlingRights;
    undo.prevHalfmoveClock = halfmoveClock;
    undo.prevHashKey = hashKey;

    Color us = sideToMove, them = Color(1 - us);

    int capSq = m.to;
    if (m.isEnPassant) capSq = m.to + (us == WHITE ? -8 : 8);
    undo.capturedSquare = capSq;
    int caseNnue = capSq;   // case de la pièce prise ; pour un roque, case de départ de la tour

    if (m.isCastleKingside || m.isCastleQueenside) {
        // Roque (classique ou 960) : on retire roi et tour, PUIS on les pose. En 960, la case
        // d'arrivée de l'un peut être la case de départ de l'autre (roi en f1, tour en g1…).
        const bool petit = m.isCastleKingside;
        const int rang = (us == WHITE) ? 0 : 7;
        const int rf = tourRoque[indiceRoque(us, petit)];
        const int kt = square(petit ? 6 : 2, rang), rt = square(petit ? 5 : 3, rang);
        pieces[us][KING] &= ~sqBB(m.from);
        pieces[us][ROOK] &= ~sqBB(rf);
        pieceOn[m.from] = NO_PIECE;
        pieceOn[rf] = NO_PIECE;
        pieces[us][KING] |= sqBB(kt);
        pieces[us][ROOK] |= sqBB(rt);
        pieceOn[kt] = KING; colorOn[kt] = us;
        pieceOn[rt] = ROOK; colorOn[rt] = us;
        hashKey ^= ZOBRIST_PIECE[us][KING][m.from] ^ ZOBRIST_PIECE[us][KING][kt]
                 ^ ZOBRIST_PIECE[us][ROOK][rf] ^ ZOBRIST_PIECE[us][ROOK][rt];
        caseNnue = rf;
    } else {
        if (m.captured != NO_PIECE) {
            pieces[them][m.captured] &= ~sqBB(capSq);
            pieceOn[capSq] = NO_PIECE;
            hashKey ^= ZOBRIST_PIECE[them][m.captured][capSq];
        }

        pieces[us][m.piece] &= ~sqBB(m.from);
        pieceOn[m.from] = NO_PIECE;
        hashKey ^= ZOBRIST_PIECE[us][m.piece][m.from];

        PieceType placedType = (m.promotion != NO_PIECE) ? m.promotion : m.piece;
        pieces[us][placedType] |= sqBB(m.to);
        pieceOn[m.to] = placedType;
        colorOn[m.to] = us;
        hashKey ^= ZOBRIST_PIECE[us][placedType][m.to];
    }

    if (epSquare != -1) hashKey ^= ZOBRIST_EP_FILE[fileOf(epSquare)];
    epSquare = -1;
    if (m.isDoublePush) {
        epSquare = m.from + (us == WHITE ? 8 : -8);
        hashKey ^= ZOBRIST_EP_FILE[fileOf(epSquare)];
    }

    int rightsBefore = castlingRights;
    if (m.piece == KING) {
        castlingRights &= (us == WHITE) ? ~(CASTLE_WK | CASTLE_WQ) : ~(CASTLE_BK | CASTLE_BQ);
    }
    // Une tour qui part de sa case de roque, ou qui y est prise, perd ce droit
    auto clearRightsForSquare = [&](int sq) {
        if (sq == tourRoque[0]) castlingRights &= ~CASTLE_WK;
        if (sq == tourRoque[1]) castlingRights &= ~CASTLE_WQ;
        if (sq == tourRoque[2]) castlingRights &= ~CASTLE_BK;
        if (sq == tourRoque[3]) castlingRights &= ~CASTLE_BQ;
    };
    clearRightsForSquare(m.from);
    clearRightsForSquare(m.to);
    int changedRights = rightsBefore ^ castlingRights;
    if (changedRights & CASTLE_WK) hashKey ^= ZOBRIST_CASTLE[0];
    if (changedRights & CASTLE_WQ) hashKey ^= ZOBRIST_CASTLE[1];
    if (changedRights & CASTLE_BK) hashKey ^= ZOBRIST_CASTLE[2];
    if (changedRights & CASTLE_BQ) hashKey ^= ZOBRIST_CASTLE[3];

    if (m.piece == PAWN || m.captured != NO_PIECE) halfmoveClock = 0; else halfmoveClock++;
    if (us == BLACK) fullmoveNumber++;
    sideToMove = them;
    hashKey ^= ZOBRIST_SIDE;
    nnue::apresCoup(this, m, us, caseNnue);
    updateOccupancy();
}

void Board::unmakeMove(const Move& m, const Undo& undo) {
    Color us = Color(1 - sideToMove);
    Color them = sideToMove;
    sideToMove = us;

    if (m.isCastleKingside || m.isCastleQueenside) {
        const bool petit = m.isCastleKingside;
        const int rang = (us == WHITE) ? 0 : 7;
        const int rf = tourRoque[indiceRoque(us, petit)];
        const int kt = square(petit ? 6 : 2, rang), rt = square(petit ? 5 : 3, rang);
        pieces[us][KING] &= ~sqBB(kt);
        pieces[us][ROOK] &= ~sqBB(rt);
        pieceOn[kt] = NO_PIECE;
        pieceOn[rt] = NO_PIECE;
        pieces[us][KING] |= sqBB(m.from);
        pieces[us][ROOK] |= sqBB(rf);
        pieceOn[m.from] = KING; colorOn[m.from] = us;
        pieceOn[rf] = ROOK; colorOn[rf] = us;
    } else {
        PieceType placedType = (m.promotion != NO_PIECE) ? m.promotion : m.piece;
        pieces[us][placedType] &= ~sqBB(m.to);
        pieceOn[m.to] = NO_PIECE;

        pieces[us][m.piece] |= sqBB(m.from);
        pieceOn[m.from] = m.piece; colorOn[m.from] = us;

        if (m.captured != NO_PIECE) {
            pieces[them][m.captured] |= sqBB(undo.capturedSquare);
            pieceOn[undo.capturedSquare] = m.captured; colorOn[undo.capturedSquare] = them;
        }
    }

    epSquare = undo.prevEpSquare;
    castlingRights = undo.prevCastlingRights;
    halfmoveClock = undo.prevHalfmoveClock;
    hashKey = undo.prevHashKey;
    if (us == BLACK) fullmoveNumber--;

    updateOccupancy();
    nnue::apresRetrait(this);
}

void Board::makeNullMove(NullUndo& undo) {
    undo.prevEpSquare = epSquare;
    if (epSquare != -1) hashKey ^= ZOBRIST_EP_FILE[fileOf(epSquare)];
    epSquare = -1;
    sideToMove = Color(1 - sideToMove);
    hashKey ^= ZOBRIST_SIDE;
}
void Board::unmakeNullMove(const NullUndo& undo) {
    sideToMove = Color(1 - sideToMove);
    hashKey ^= ZOBRIST_SIDE;
    if (undo.prevEpSquare != -1) hashKey ^= ZOBRIST_EP_FILE[fileOf(undo.prevEpSquare)];
    epSquare = undo.prevEpSquare;
}

Bitboard Board::attackersTo(int sq, Bitboard occ) const {
    Bitboard result = 0;
    // Pions : un pion blanc en X attaque sq si sq est dans PAWN_ATTACKS[WHITE][X], donc on
    // inverse la perspective en partant de sq.
    result |= PAWN_ATTACKS[BLACK][sq] & pieces[WHITE][PAWN];
    result |= PAWN_ATTACKS[WHITE][sq] & pieces[BLACK][PAWN];
    result |= KNIGHT_ATTACKS[sq] & (pieces[WHITE][KNIGHT] | pieces[BLACK][KNIGHT]);
    result |= KING_ATTACKS[sq] & (pieces[WHITE][KING] | pieces[BLACK][KING]);
    Bitboard rq = pieces[WHITE][ROOK] | pieces[BLACK][ROOK] | pieces[WHITE][QUEEN] | pieces[BLACK][QUEEN];
    result |= rookAttacks(sq, occ) & rq;
    Bitboard bq = pieces[WHITE][BISHOP] | pieces[BLACK][BISHOP] | pieces[WHITE][QUEEN] | pieces[BLACK][QUEEN];
    result |= bishopAttacks(sq, occ) & bq;
    return result & occ;
}

// Valeurs utilisees uniquement par SEE (centipions, coherentes avec eval.h)
static const int SEE_VALUE[PIECE_NB] = { 100, 320, 330, 500, 900, 10000 };

int Board::see(const Move& m) const {
    // Roque : rien n'est pris (en Chess960, m.to est la case de sa propre tour), et les cases du
    // roi ne sont pas attaquées (règle du roque) : échange nul.
    if (m.isCastleKingside || m.isCastleQueenside) return 0;
    const int to = m.to;
    Color us = sideToMove;

    // gain[d] = meilleur resultat garanti pour le camp au trait a la profondeur d de l'echange
    int gain[32];
    int d = 0;

    int captured = (m.isEnPassant) ? PAWN : (int)pieceOn[to];
    gain[0] = (captured == NO_PIECE) ? 0 : SEE_VALUE[captured];

    Bitboard occ = allOccupied;
    occ &= ~sqBB(m.from);
    if (m.isEnPassant) occ &= ~sqBB(m.to + (us == WHITE ? -8 : 8));

    int attackerType = m.piece;
    Bitboard attackers = attackersTo(to, occ);
    Color side = Color(1 - us);

    while (true) {
        d++;
        // valeur que le camp 'side' peut esperer en reprenant : il capture la piece qui vient
        // d'arriver sur 'to', mais s'expose a une reprise a son tour.
        gain[d] = SEE_VALUE[attackerType] - gain[d - 1];

        // Trouver le plus petit attaquant restant du camp 'side' (toujours reprendre avec la
        // piece la moins chere).
        Bitboard sideAttackers = attackers & occupied[side] & occ;
        if (!sideAttackers) break;

        int foundType = -1, foundSq = -1;
        for (int pt = PAWN; pt <= KING; pt++) {
            Bitboard candidates = sideAttackers & pieces[side][pt];
            if (candidates) { foundType = pt; foundSq = bitScanForward(candidates); break; }
        }
        if (foundType < 0) break;

        occ &= ~sqBB(foundSq);
        // Retirer cette piece peut degager une attaque en rayon derriere elle (piece "clouee
        // derriere") : on recalcule les attaquants glissants.
        attackers = attackersTo(to, occ);

        attackerType = foundType;
        side = Color(1 - side);
        if (d >= 30) break; // securite : jamais atteint en pratique
    }

    // Remontee : a chaque niveau, le camp peut refuser l'echange s'il est defavorable pour lui.
    while (--d > 0) {
        gain[d - 1] = -std::max(-gain[d - 1], gain[d]);
    }
    return gain[0];
}

void Board::print() const {
    const char* letters = "PNBRQK";
    for (int r = 7; r >= 0; r--) {
        printf("%d  ", r + 1);
        for (int f = 0; f < 8; f++) {
            int sq = square(f, r);
            if (pieceOn[sq] == NO_PIECE) { printf(". "); continue; }
            char c = letters[pieceOn[sq]];
            if (colorOn[sq] == BLACK) c = tolower(c);
            printf("%c ", c);
        }
        printf("\n");
    }
    printf("   a b c d e f g h\n");
}

bool Board::loadFEN(const std::string& fen) {
    clear();
    int i = 0;
    int rank = 7, file = 0;
    // 1) placement des pieces
    for (; i < (int)fen.size() && fen[i] != ' '; i++) {
        char c = fen[i];
        if (c == '/') { rank--; file = 0; continue; }
        if (isdigit((unsigned char)c)) { file += c - '0'; continue; }
        Color col = isupper((unsigned char)c) ? WHITE : BLACK;
        PieceType pt;
        switch (tolower(c)) {
            case 'p': pt = PAWN; break; case 'n': pt = KNIGHT; break;
            case 'b': pt = BISHOP; break; case 'r': pt = ROOK; break;
            case 'q': pt = QUEEN; break; case 'k': pt = KING; break;
            default: return false;
        }
        // Borner AVANT d'ecrire : une rangee trop longue (« ppppppppp ») debordait sur la
        // rangee suivante, et la derniere debordait du tableau.
        if (rank < 0 || file > 7) return false;
        int sq = square(file, rank);
        pieces[col][pt] |= sqBB(sq);
        pieceOn[sq] = pt; colorOn[sq] = col;
        file++;
    }
    // VALIDER le placement. Une FEN malformee doit etre REFUSEE, et non chargee a moitie :
    // l'adaptateur UCI recoit ses positions d'une interface tierce, et un moteur qui accepte
    // une position absurde joue des coups absurdes sans que personne ne sache pourquoi.
    // Les huit rangees doivent etre presentes et completes.
    if (rank != 0 || file != 8) return false;
    // Exactement un roi par camp : le moteur suppose leur presence partout (inCheck,
    // isSquareAttacked, evaluation). Sans ce controle, une FEN sans roi provoquait un acces
    // hors bornes au premier bitScanForward sur un bitboard vide.
    if (popCount(pieces[WHITE][KING]) != 1 || popCount(pieces[BLACK][KING]) != 1) return false;

    while (i < (int)fen.size() && fen[i] == ' ') i++;
    // 2) trait. La lettre doit etre w ou b : tout autre caractere signale une FEN qui n'est
    // pas celle qu'on croit, et le defaut silencieux « tout ce qui n'est pas b vaut w »
    // transformait une faute de frappe en partie jouee du mauvais cote.
    if (i >= (int)fen.size() || (fen[i] != 'w' && fen[i] != 'b')) return false;
    sideToMove = (fen[i] == 'b') ? BLACK : WHITE;
    while (i < (int)fen.size() && fen[i] != ' ') i++;
    while (i < (int)fen.size() && fen[i] == ' ') i++;
    // 3) droits de roque : KQkq (tour la plus extérieure de chaque côté du roi, aussi en 960 :
    // X-FEN), ou lettres de colonne de la tour (Shredder-FEN : HAha, ou BGbg en 960). Une tour de
    // roque hors de a/h, ou un roi hors de e, fait passer la position en Chess960. Un droit sans
    // roi sur sa première rangée ou sans tour à la case dite est ignoré (FEN approximative).
    castlingRights = 0;
    tourRoque[0] = 7; tourRoque[1] = 0; tourRoque[2] = 63; tourRoque[3] = 56;
    chess960 = false;
    for (; i < (int)fen.size() && fen[i] != ' '; i++) {
        const char c = fen[i];
        if (c == '-') continue;
        const bool blanc = (c >= 'A' && c <= 'Z');
        const char l = blanc ? (char)(c - 'A' + 'a') : c;
        if (l != 'k' && l != 'q' && (l < 'a' || l > 'h')) return false;
        const Color couleur = blanc ? WHITE : BLACK;
        const int rang = blanc ? 0 : 7;
        const int roi = bitScanForward(pieces[couleur][KING]);
        if (rankOf(roi) != rang) continue;
        const Bitboard tours = pieces[couleur][ROOK];
        int tour = -1;
        if (l == 'k') {            // tour la plus à droite du roi
            for (int f = 7; f > fileOf(roi); f--) if (tours & sqBB(square(f, rang))) { tour = square(f, rang); break; }
        } else if (l == 'q') {     // tour la plus à gauche du roi
            for (int f = 0; f < fileOf(roi); f++) if (tours & sqBB(square(f, rang))) { tour = square(f, rang); break; }
        } else if (tours & sqBB(square(l - 'a', rang))) {
            tour = square(l - 'a', rang);
        }
        if (tour < 0 || fileOf(tour) == fileOf(roi)) continue;
        const bool petit = fileOf(tour) > fileOf(roi);
        castlingRights |= blanc ? (petit ? CASTLE_WK : CASTLE_WQ) : (petit ? CASTLE_BK : CASTLE_BQ);
        tourRoque[indiceRoque(couleur, petit)] = (int8_t)tour;
        if (fileOf(roi) != 4 || fileOf(tour) != (petit ? 7 : 0)) chess960 = true;
    }
    while (i < (int)fen.size() && fen[i] == ' ') i++;
    // 4) case de prise en passant
    epSquare = -1;
    if (i < (int)fen.size() && fen[i] != '-') {
        if (i + 1 >= (int)fen.size()) return false;
        const int f = fen[i] - 'a';
        const int r = fen[i + 1] - '1';
        if (f < 0 || f > 7 || r < 0 || r > 7) return false;
        i += 2;
        epSquare = square(f, r);
    } else if (i < (int)fen.size()) { i++; }
    while (i < (int)fen.size() && fen[i] == ' ') i++;
    // 5) horloge des 50 coups / 6) numero de coup (optionnels, valeurs par defaut sinon)
    halfmoveClock = 0; fullmoveNumber = 1;
    if (i < (int)fen.size()) sscanf(fen.c_str() + i, "%d %d", &halfmoveClock, &fullmoveNumber);

    updateOccupancy();
    hashKey = computeHashFromScratch(*this);
    return true;
}
