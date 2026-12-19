// SPDX-License-Identifier: GPL-3.0-or-later
#include "../engine/nnue.h"
#include "game.h"
#include "../engine/eval.h"
#include "../engine/book.h"
#include "langue.h"
#include <algorithm>
#include <cstdlib>
#include <thread>

// ===== Niveaux =====
// Valeurs reprises telles quelles de la version web, ou elles ont ete mesurees en tournoi
// contre Stockfish bride. Ne pas les changer sans remesurer : le niveau "debutant" en
// particulier est sensible au plafond de profondeur.
//
// Avance : gestion du temps (limite souple 3 s, dure 10 s). Le coup est joue vite quand le
// meilleur coup reste stable (des 1,2 s environ), en 2 a 4 s d'ordinaire, et jusqu'a 10 s quand
// il change ou que le score chute. Mesure en match : +73 ± 17 Elo contre un temps fixe a
// consommation egale (nnue/README.md, section 8). Les autres niveaux sont bornes par leur
// profondeur bien avant leur limite de temps : la gestion du temps n'y change rien.
static const LevelConfig LEVELS[4] = {
    { "Debutant",   100,   0,  2 },
    { "Facile",     200,  35,  4 },
    { "Moyen",     1000,  60,  8 },
    { "Avance",   10000, 100, 64, 3000 },
};

const LevelConfig& levelConfig(Level l) {
    int i = (int)l;
    if (i < 0 || i > 3) i = 2;
    return LEVELS[i];
}

bool estTermine(GameState s) { return s != GameState::EnCours; }

std::string libelleEtat(GameState s) {
    switch (s) {
        case GameState::EnCours:                   return "";
        case GameState::MatBlancsGagnent:          return T(Txt::MatBlancs);
        case GameState::MatNoirsGagnent:           return T(Txt::MatNoirs);
        case GameState::Pat:                       return T(Txt::Pat);
        case GameState::NulleRepetition:           return T(Txt::NulleRepetition);
        case GameState::NulleCinquanteCoups:       return T(Txt::NulleCinquante);
        case GameState::NulleMaterielInsuffisant:  return T(Txt::NulleMateriel);
    }
    return "";
}

// ===== Initialisation du moteur =====
void Game::initEngineOnce() {
    static bool fait = false;
    if (fait) return;
    fait = true;
    initAttackTables();   // appelle initMagics() en interne
    initZobrist();
    initTranspositionTable(64);
    nnue::chargerIntegre();   // réseau NNUE compilé dans l'exécutable (core/engine/nnue_reseau.inc)

    // Recherche multicœur (Lazy SMP) : utilisée par le niveau Avancé, l'analyse et l'indice.
    // Les niveaux bridés (searchAllRootMoves) restent sur un seul fil.
#if defined(__EMSCRIPTEN__)
    definirNombreFils(1);                       // pas de fils en WebAssembly
#else
    const int hw = (int)std::thread::hardware_concurrency();
  #if defined(__ANDROID__)
    definirNombreFils(std::clamp(hw / 2, 1, 4)); // téléphone : préserver batterie et chaleur
  #else
    definirNombreFils(std::clamp(hw - 1, 1, 8)); // garder un cœur libre pour l'interface
  #endif
#endif
}

Game::Game() {
    initEngineOnce();
    nouvellePartie(WHITE);
}

void Game::nouvellePartie(Color couleurJoueur) {
    // Vider la table de transposition entre deux parties : des entrees d'une partie precedente
    // restent valides (le hachage est correct), mais gonflent inutilement les collisions.
    initTranspositionTable(64);
    oublierHistoriques();     // historiques conservés d'un coup à l'autre (HistGarde) : nouvelle partie
    m_board.setStartPos();
    m_hashes.clear();
    m_hashes.push_back(m_board.hashKey);
    m_joues.clear();
    m_couleurJoueur = couleurJoueur;
    m_eval = 0;
    m_fenDepart = m_board.toFEN();
    rafraichir();
}

bool Game::nouvellePartieDepuisFEN(const std::string& fen, Color couleurJoueur) {
    Board b;
    if (!b.loadFEN(fen)) return false;
    if (popCount(b.pieces[WHITE][KING]) != 1 || popCount(b.pieces[BLACK][KING]) != 1) return false;
    // Le camp qui n'a pas le trait ne doit pas etre en echec : la position serait illegale
    // (le roi pourrait etre pris) et le moteur n'est pas fait pour elle.
    if (b.inCheck(b.sideToMove == WHITE ? BLACK : WHITE)) return false;
    initTranspositionTable(64);
    oublierHistoriques();
    m_board = b;
    m_hashes.clear();
    m_hashes.push_back(m_board.hashKey);
    m_joues.clear();
    m_couleurJoueur = couleurJoueur;
    m_eval = 0;
    m_fenDepart = m_board.toFEN();
    rafraichir();
    return true;
}

// ===== Detection de fin de partie =====

// Materiel insuffisant pour mater : aucun pion, aucune piece lourde, et au plus une piece
// mineure par camp. Volontairement conservateur : on ne declare nulle que dans les cas ou
// le mat est reellement impossible, jamais dans les finales seulement difficiles.
static bool materielInsuffisant(const Board& b) {
    for (int c = 0; c < COLOR_NB; c++) {
        if (b.pieces[c][PAWN] || b.pieces[c][ROOK] || b.pieces[c][QUEEN]) return false;
    }
    for (int c = 0; c < COLOR_NB; c++) {
        int mineures = popCount(b.pieces[c][KNIGHT]) + popCount(b.pieces[c][BISHOP]);
        if (mineures > 1) return false;
    }
    return true;
}

void Game::rafraichir() {
    m_legaux.clear();
    generateLegalMoves(m_board, m_legaux);

    if (m_legaux.empty()) {
        if (m_board.inCheck(m_board.sideToMove)) {
            m_etat = (m_board.sideToMove == WHITE) ? GameState::MatNoirsGagnent
                                                   : GameState::MatBlancsGagnent;
        } else {
            m_etat = GameState::Pat;
        }
        return;
    }
    if (debugIsRepetitionDraw(m_board, m_hashes)) { m_etat = GameState::NulleRepetition; return; }
    if (m_board.halfmoveClock >= 100)             { m_etat = GameState::NulleCinquanteCoups; return; }
    if (materielInsuffisant(m_board))             { m_etat = GameState::NulleMaterielInsuffisant; return; }
    m_etat = GameState::EnCours;
}

int Game::caseEchec() const {
    if (!m_board.inCheck(m_board.sideToMove)) return -1;
    Bitboard roi = m_board.pieces[m_board.sideToMove][KING];
    if (!roi) return -1;
    return bitScanForward(roi);
}

// ===== Coups =====

std::vector<Move> Game::coupsDepuis(int from) const {
    std::vector<Move> r;
    for (const Move& m : m_legaux) if (m.from == from) r.push_back(m);
    return r;
}

bool Game::trouverCoup(int from, int to, PieceType promotion, Move& out) const {
    for (const Move& m : m_legaux) {
        if (m.from == from && m.to == to && m.promotion == promotion) { out = m; return true; }
    }
    return false;
}

bool Game::estPromotion(int from, int to) const {
    for (const Move& m : m_legaux) {
        if (m.from == from && m.to == to && m.promotion != NO_PIECE) return true;
    }
    return false;
}

// La notation algebrique est NATIONALE : Cf3 en francais, Nf3 en anglais, Sf3 en allemand.
// Les lettres viennent donc de la langue courante (voir langue.cpp).
static char lettrePiece(PieceType pt) { return lettreNotation(pt); }

// Game delegue : une seule implementation de la notation pour le solo et pour l'en ligne.
std::string Game::notationDe(const Move& m) {
    return notationCoup(m_board, m_legaux, m);
}

std::string notationCoup(Board& b, const std::vector<Move>& legaux, const Move& m) {
    std::string s;
    if (m.isCastleKingside)       s = "O-O";
    else if (m.isCastleQueenside) s = "O-O-O";
    else if (m.piece == PAWN) {
        if (m.captured != NO_PIECE || m.isEnPassant) {
            s += (char)('a' + fileOf(m.from));
            s += 'x';
        }
        s += squareName(m.to);
        if (m.promotion != NO_PIECE) { s += '='; s += lettrePiece(m.promotion); }
    } else {
        s += lettrePiece(m.piece);
        // Desambiguisation : si une autre piece du meme type peut aussi aller sur cette case,
        // il faut preciser la colonne, ou la ligne, ou les deux.
        bool memeColonne = false, memeLigne = false, ambigu = false;
        for (const Move& o : legaux) {
            if (o.piece != m.piece || o.to != m.to || o.from == m.from) continue;
            ambigu = true;
            if (fileOf(o.from) == fileOf(m.from)) memeColonne = true;
            if (rankOf(o.from) == rankOf(m.from)) memeLigne = true;
        }
        if (ambigu) {
            if (!memeColonne)     s += (char)('a' + fileOf(m.from));
            else if (!memeLigne)  s += (char)('1' + rankOf(m.from));
            else { s += (char)('a' + fileOf(m.from)); s += (char)('1' + rankOf(m.from)); }
        }
        if (m.captured != NO_PIECE) s += 'x';
        s += squareName(m.to);
    }

    // Suffixe d'echec ou de mat : il faut jouer le coup pour le savoir.
    Undo u;
    b.makeMove(m, u);
    bool echec = b.inCheck(b.sideToMove);
    if (echec) {
        std::vector<Move> reponses;
        generateLegalMoves(b, reponses);
        s += reponses.empty() ? '#' : '+';
    }
    b.unmakeMove(m, u);
    return s;
}

CauseFin causeDeFin(const Board& b, const std::vector<Move>& legaux) {
    if (!legaux.empty()) return CauseFin::Aucune;
    Board copie = b;                               // inCheck n'est pas const
    if (!copie.inCheck(copie.sideToMove)) return CauseFin::Pat;
    // Le camp AU TRAIT est celui qui subit le mat ; c'est donc l'autre qui gagne.
    return (copie.sideToMove == BLACK) ? CauseFin::MatBlancsGagnent
                                       : CauseFin::MatNoirsGagnent;
}

// ===== Deduction du coup joue, pour la partie en ligne =====

// Deux positions ont-elles les memes pieces aux memes cases ? On compare le PLACEMENT seul,
// et non la FEN entiere : les droits de roque de la FEN du serveur sont reconstruits a partir
// de drapeaux « a deja bouge », donc une comparaison textuelle rejetterait des positions
// pourtant identiques. Le placement suffit : parmi les coups legaux d'une meme position, deux
// coups distincts ne menent jamais au meme placement.
static bool memePlacement(const Board& a, const Board& b) {
    for (int sq = 0; sq < SQ_NB; ++sq) {
        if (a.pieceOn[sq] != b.pieceOn[sq]) return false;
        if (a.pieceOn[sq] != NO_PIECE && a.colorOn[sq] != b.colorOn[sq]) return false;
    }
    return true;
}

static bool chercherSuite(Board& b, const Board& cible, int reste, bool verifierTrait,
                          std::vector<Move>& out) {
    // Le trait fait partie de la cible : sans lui, une suite de deux coups pourrait etre
    // retenue la ou un seul coup suffisait.
    if (!out.empty() && (!verifierTrait || b.sideToMove == cible.sideToMove) &&
        memePlacement(b, cible)) return true;
    if (reste <= 0) return false;

    std::vector<Move> legaux;
    generateLegalMoves(b, legaux);
    for (const Move& m : legaux) {
        Undo u;
        b.makeMove(m, u);
        out.push_back(m);
        bool trouve = chercherSuite(b, cible, reste - 1, verifierTrait, out);
        b.unmakeMove(m, u);        // restaurer AVANT de rendre : l'appelant reprend la main
        if (trouve) return true;
        out.pop_back();
    }
    return false;
}

bool deduireCoups(const Board& avant, const std::string& fenApres,
                  std::vector<Move>& coups, int profondeurMax) {
    coups.clear();
    Board cible;
    if (!cible.loadFEN(fenApres)) return false;

    Board travail = avant;
    if (chercherSuite(travail, cible, profondeurMax, true, coups)) return true;

    // SECONDE CHANCE, a un seul demi-coup et sans verifier le trait.
    //
    // Les serveurs anterieurs au correctif ne mettaient pas current_turn a jour quand le coup
    // terminait la partie : l'etat final annoncait le trait au camp qui venait de jouer, et le
    // coup de mat etait alors introuvable. Le relachement est sans danger a un seul demi-coup,
    // ou le placement suffit a designer le coup — c'est seulement pour distinguer un demi-coup
    // de deux que le trait est necessaire. On ne l'accorde donc pas au-dela.
    travail = avant;
    coups.clear();
    return chercherSuite(travail, cible, 1, false, coups);
}

void Game::jouer(const Move& m) {
    PlayedMove pm;
    pm.move = m;
    pm.notation = notationDe(m);     // AVANT de jouer : la desambiguisation a besoin de m_legaux
    m_board.makeMove(m, pm.undo);
    m_hashes.push_back(m_board.hashKey);
    pm.evalApres = m_eval;           // valeur provisoire, mise a jour par l'appelant
    m_joues.push_back(pm);
    rafraichir();
}

bool Game::annulerDemiCoup() {
    if (m_joues.empty()) return false;
    PlayedMove pm = m_joues.back();
    m_joues.pop_back();
    m_board.unmakeMove(pm.move, pm.undo);
    if (!m_hashes.empty()) m_hashes.pop_back();
    rafraichir();
    return true;
}

bool Game::peutAnnuler() const {
    // Les demi-coups alternent en partant des Blancs : celui d'indice i a ete joue par les
    // Blancs si i est pair. Le joueur a donc joue des qu'un indice de SA couleur existe, ce
    // qui se resume a : un demi-coup suffit s'il a les Blancs, il en faut deux s'il a les Noirs.
    size_t n = m_joues.size();
    return (m_couleurJoueur == WHITE) ? (n >= 1) : (n >= 2);
}

bool Game::annulerCoupJoueur() {
    // Refuser quand SEUL l'ordinateur a joue. Defaire son coup d'ouverture rendrait le trait
    // a l'ordinateur sans avoir annule le moindre coup du joueur : la partie resterait en
    // attente d'un camp qui ne rejoue pas, et le jeu paraitrait bloque.
    if (!peutAnnuler()) return false;
    // Annuler un demi-coup, puis continuer jusqu'a ce que le trait revienne au joueur.
    // Cas typique : apres le coup du moteur il faut en defaire deux ; si le joueur vient de
    // jouer et que le moteur n'a pas encore repondu, un seul suffit.
    annulerDemiCoup();
    if (!auJoueur() && !m_joues.empty()) annulerDemiCoup();
    return true;
}

// ===== Appels au moteur =====

Move choisirCoupMoteur(Board b, const std::vector<uint64_t>& hashes, Level niveau,
                       int* depthReached, uint64_t* nodes, int* scoreCp) {
    const LevelConfig& cfg = levelConfig(niveau);

    // Un seul coup legal : inutile de reflechir, quel que soit le niveau.
    {
        std::vector<Move> legaux;
        generateLegalMoves(b, legaux);
        if (legaux.size() == 1) {
            if (depthReached) *depthReached = 0;
            if (nodes) *nodes = 0;
            if (scoreCp) *scoreCp = 0;
            return legaux[0];
        }
    }

    Move coupLivre = probeOpeningBook(b);
    if (coupLivre.from >= 0) {
        if (depthReached) *depthReached = 0;
        if (nodes) *nodes = 0;
        if (scoreCp) *scoreCp = 0;
        return coupLivre;
    }

    if (cfg.skill >= 100) {
        SearchResult r = searchBestMove(b, cfg.depthCap, cfg.timeMs, hashes, nullptr, cfg.tempsSoupleMs);
        if (depthReached) *depthReached = r.depthReached;
        if (nodes) *nodes = r.nodes;
        if (scoreCp) *scoreCp = (b.sideToMove == WHITE) ? r.score : -r.score;
        return r.bestMove;
    }

    // Bridage de force : on classe TOUS les coups racine par qualite reelle (fenetre complete)
    // et on en tire un deliberement moins bon. Un adversaire qui joue constamment en dessous
    // de son niveau est bien plus agreable qu'un adversaire qui joue juste puis donne une piece.
    int prof = 0; uint64_t nds = 0;
    std::vector<ScoredMove> moves = searchAllRootMoves(b, cfg.depthCap, cfg.timeMs, hashes, &prof, &nds);
    if (depthReached) *depthReached = prof;
    if (nodes) *nodes = nds;
    if (moves.empty()) { if (scoreCp) *scoreCp = 0; return Move(); }

    // Tolerance QUADRATIQUE : une tolerance lineaire rendait les niveaux 0/30/60 indiscernables.
    int gap = 100 - cfg.skill;
    int tolerance = gap * gap * 250 / 10000;

    int meilleur = moves[0].score;
    size_t candidats = 1;
    while (candidats < moves.size() && moves[candidats].score >= meilleur - tolerance) candidats++;

    size_t choix = (candidats > 1) ? (size_t)(rand() % (int)candidats) : 0;
    if (scoreCp) *scoreCp = (b.sideToMove == WHITE) ? moves[choix].score : -moves[choix].score;
    return moves[choix].move;
}

bool coupDepuisUCI(const Board& position, const std::string& uci, Move& coup) {
    if (uci.size() < 4 || uci.size() > 5) return false;

    const int colonneDepart  = uci[0] - 'a';
    const int rangeeDepart   = uci[1] - '1';
    const int colonneArrivee = uci[2] - 'a';
    const int rangeeArrivee  = uci[3] - '1';
    if (colonneDepart  < 0 || colonneDepart  > 7 || rangeeDepart  < 0 || rangeeDepart  > 7) return false;
    if (colonneArrivee < 0 || colonneArrivee > 7 || rangeeArrivee < 0 || rangeeArrivee > 7) return false;

    PieceType promotion = NO_PIECE;
    if (uci.size() == 5) {
        switch (uci[4]) {
            case 'n': case 'N': promotion = KNIGHT; break;
            case 'b': case 'B': promotion = BISHOP; break;
            case 'r': case 'R': promotion = ROOK;   break;
            case 'q': case 'Q': promotion = QUEEN;  break;
            // Un pion ne promeut ni en pion ni en roi : une telle notation est malformee.
            default: return false;
        }
    }

    const int depart  = square(colonneDepart,  rangeeDepart);
    const int arrivee = square(colonneArrivee, rangeeArrivee);

    Board copie = position;      // generateLegalMoves prend une reference non constante
    std::vector<Move> legaux;
    generateLegalMoves(copie, legaux);
    for (const Move& m : legaux) {
        if (m.from != depart || m.to != arrivee) continue;
        // Sur une case de promotion, plusieurs coups legaux partagent depart et arrivee : seule
        // la piece choisie les distingue. Une notation a quatre caracteres y est ambigue, et
        // UCI exige la cinquieme lettre — on refuse plutot que de promouvoir en dame d'office.
        if (m.promotion != promotion) continue;
        coup = m;
        return true;
    }
    return false;
}

int evaluerPosition(Board b, const std::vector<uint64_t>& hashes) {
    // Profondeur 6 plutot que l'evaluation statique : a profondeur 1 le score etait grossier
    // (la position initiale, equilibree, ressortait a +0,6 pion). 200 ms sont sans consequence,
    // cette fonction n'est appelee qu'apres une annulation.
    SearchResult r = searchBestMove(b, 6, 200, hashes);
    return (b.sideToMove == WHITE) ? r.score : -r.score;
}
