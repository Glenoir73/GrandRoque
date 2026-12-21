// SPDX-License-Identifier: GPL-3.0-or-later
// ============================================================================================
// Recherche alpha-bêta (réécrite en décembre 2026 sous le nom de « recherche 2 », seule recherche
// du moteur depuis le 13 décembre ; l'ancienne a été retirée, voir nnue/README.md).
//
// Écrite d'après les idées de Stockfish (pas son code) :
// - tri par étapes : coup de table, bonnes prises, tueurs et contre-coup, coups calmes notés par
//   des historiques à gravité (principal selon les cases menacées, continuation sur 1, 2, 4 et
//   6 demi-coups, bonus aux échecs directs), mauvaises prises ;
// - élagages : razoring, RFP, coup nul (vérifié à grande profondeur), ProbCut, IIR, LMP,
//   futilité et SEE sur la profondeur réduite ;
// - extensions singulières (doubles, négatives, multi-coupure), ajustement de profondeur a
//   posteriori d'après la réduction du parent ;
// - LMR continue réglée par les statistiques, re-recherche un niveau moins profonde ;
// - correction de l'évaluation statique par les erreurs passées (pions, mineures, pièces) ;
// - quiescence avec table de transposition et parades aux échecs.
//
// La racine (approfondissement itératif, aspiration, temps, fils multiples) est dans search.cpp.
// Inclus dans search.cpp (partage ses structures et fonctions statiques).
// Paramètres : MargesRecherche (options UCI du même nom), en centipions à l'échelle de nos notes.
// ============================================================================================

// Option Desactiver : composantes désactivables pour le diagnostic (somme de bits, 0 en jeu).
enum : int {
    D_RAZ = 1, D_RFP = 2, D_NUL_CUT = 4, D_IIR = 8, D_PROBCUT = 16, D_LMP = 32,
    D_FUT_CALME = 64, /* 128 : ancien élagage par l'historique */ D_SEE = 256, D_FUT_PRISE = 512, D_SING = 1024,
    D_LMR_STATS = 2048, D_PLUS = 4096, D_QS_FUT = 8192,
    D_LMR = 16384, D_NUL = 32768, D_QS_SEE = 65536
};
static inline bool actif(int bit) { return !(g_m.desactiver & bit); }

static int quiescence(EtatFil& e, Board& b, int alpha, int beta, int ply);
static int negamax(EtatFil& e, Board& b, int depth, int alpha, int beta, int ply, Move lastMove = Move(),
                   Move exclu = Move(), bool cut = false);

// Bonus et malus des historiques (±16384, gravité) selon la profondeur.
static inline int histBonus(int d) { return std::clamp(g_m.histBonus * d - g_m.histBonus / 2, 0, g_m.histBonusMax); }
static inline int histMalus(int d) { return std::clamp(g_m.histMalus * d - g_m.histMalus / 4, 0, g_m.histMalusMax); }

// Historique principal [camp][départ menacé][arrivée menacée][départ][arrivée] (statPrinc).
static inline int16_t& histPrinc(EtatFil& e, Color c, const Move& m, Bitboard menaces) {
    return e.statPrinc[c][(menaces >> m.from) & 1][(menaces >> m.to) & 1][m.from][m.to];
}
// Note de tri d'un coup calme : 2 × principal + continuations 1, 2, 4 et 6 demi-coups.
// (Un historique par structure de pions, à la Stockfish, a été essayé le 18 décembre 2026 :
// +2,0 ± 5,3 Elo dans le tri seul, non concluant ; −4,5 ± 5,6 aussi dans la LMR, H0. Retiré.
// Un historique des premiers niveaux (ply < 4, à la Stockfish) : −0,1 ± 5,3, neutre. Retiré.)
static inline int noteCalme(EtatFil& e, Color c, const Move& m, int ply, Bitboard menaces) {
    int s = 2 * histPrinc(e, c, m, menaces);
    for (int j = 0; j < 4; j++)
        if (const int16_t* v = entreeStat(e, j, c, m, ply)) s += *v;
    return s;
}
// Note statistique pour la LMR (Stockfish : 2 × principal + continuations 1 et 2).
static inline int noteLmr(EtatFil& e, Color c, const Move& m, int ply, Bitboard menaces) {
    int s = 2 * histPrinc(e, c, m, menaces);
    for (int j = 0; j < 2; j++)
        if (const int16_t* v = entreeStat(e, j, c, m, ply)) s += *v;
    return s;
}
static inline void majCalme(EtatFil& e, Color c, const Move& m, int ply, Bitboard menaces, int bonus) {
    majCapHist(histPrinc(e, c, m, menaces), bonus);
    for (int j = 0; j < 4; j++)
        if (int16_t* v = entreeStat(e, j, c, m, ply)) majCapHist(*v, j < 2 ? bonus : bonus / 2);
}
// Échec direct donné par un coup calme (les échecs à la découverte ne sont pas vus).
static inline bool echecDirect(const Board& b, const Move& m) {
    const Color nous = b.sideToMove, eux = (Color)(1 - nous);
    const Bitboard roi = b.pieces[eux][KING];
    if (!roi) return false;
    const int r = bitScanForward(roi);
    const Bitboard occ = (b.allOccupied ^ sqBB(m.from)) | sqBB(m.to);
    switch (m.piece) {
    case PAWN:   return PAWN_ATTACKS[nous][m.to] & roi;
    case KNIGHT: return KNIGHT_ATTACKS[m.to] & roi;
    case BISHOP: return bishopAttacks(r, occ) & sqBB(m.to);
    case ROOK:   return rookAttacks(r, occ) & sqBB(m.to);
    case QUEEN:  return queenAttacks(r, occ) & sqBB(m.to);
    default:     return false;
    }
}
static inline int16_t& histPrise(EtatFil& e, const Move& m) {
    return e.capHist[m.piece][m.to][m.captured == NO_PIECE ? PAWN : m.captured];
}

// Tri : coup de table, bonnes prises (SEE ≥ 0, valeur + historique des prises), coups calmes
// (statistiques), mauvaises prises.
// Légalité d'un coup pseudo-légal : hors échec, seuls un coup de roi, une prise en passant ou le
// déplacement d'une pièce clouée peuvent exposer notre roi. Les autres sont légaux d'office et
// le test d'échec après les avoir joués est épargné (même résultat, mêmes nœuds).
// `clou` = b.clouees(nous) hors échec, ~0 en échec (tout coup est alors vérifié).
static inline bool legalSur(const Move& m, Bitboard clou) {
    return m.piece != KING && !m.isEnPassant && !(clou & sqBB(m.from));
}

static void trierCoups(EtatFil& e, const Board& b, std::vector<Move>& coups, int ply, const Move& ttMove,
                    Bitboard menaces, const Move& contre = Move()) {
    std::vector<std::pair<int, Move>>& t = e.tri[ply];
    t.clear();
    const Color c = b.sideToMove;
    for (const Move& m : coups) {
        int s;
        if (ttMove.from >= 0 && sameMove(m, ttMove)) s = 1 << 30;
        else if (m.captured != NO_PIECE || m.promotion == QUEEN) {
            const int valeur = (m.captured != NO_PIECE ? 7 * PIECE_VALUE[m.captured] : 0)
                             + (m.promotion == QUEEN ? 7 * PIECE_VALUE[QUEEN] : 0) + histPrise(e, m) / 4;
            s = (b.see(m) >= 0 ? (1 << 28) : -(1 << 28)) + valeur;
        } else if (ply < MAX_PLY && sameMove(m, e.killers[ply][0])) {
            s = (1 << 27) + 2;
        } else if (ply < MAX_PLY && sameMove(m, e.killers[ply][1])) {
            s = (1 << 27) + 1;
        } else if (contre.from >= 0 && sameMove(m, contre)) {
            s = 1 << 27;
        } else {
            s = noteCalme(e, c, m, ply, menaces);
        }
        t.emplace_back(s, m);
    }
}

// Sélection des coups par étapes (comme Stockfish) : coup de table, bonnes prises, tueurs et
// contre-coup, coups calmes (notés seulement si on y arrive), mauvaises prises. Si le coup de
// table ou une prise coupe, les coups calmes ne sont jamais notés : c'est l'essentiel du gain.
// La SEE d'une prise n'est calculée qu'au moment de la choisir (une prise perdante passe alors
// aux mauvaises prises) et reste disponible pour les élagages (seeConnue / see).
// Les menaces (pour noter les coups calmes) ne sont calculées qu'à la première demande.
struct Menaces {
    const Board& b;
    Bitboard v = 0;
    bool ok = false;
    explicit Menaces(const Board& b_) : b(b_) {}
    Bitboard get() { if (!ok) { v = attaquesDe(b, (Color)(1 - b.sideToMove)); ok = true; } return v; }
};

struct Selecteur {
    EtatFil& e;
    const Board& b;
    int ply;
    Move tt, k1, k2, contre;
    Menaces& menaces;
    std::vector<std::pair<int, Move>>& prises;
    std::vector<std::pair<int, Move>>& calmes;
    // Mauvaises prises : indices dans `prises` (les cases avant ip ne bougent plus) et leur SEE,
    // par valeur décroissante ; sous-promotions : indices dans e.coups[ply]. Tableaux d'entiers
    // non initialisés : un tableau de Move serait construit à chaque nœud (coûteux).
    int mauvIdx[128], mauvSee[128];
    int sousIdx[32];
    int nMauvaises = 0, iMauvaises = 0, nSous = 0, iSous = 0;
    int phase = 0;
    size_t ip = 0, ic = 0;
    bool ttTrouve = false, calmesNotes = false, calmesGeneres = false;
    int specIndex = 0;
    bool seeConnue = false;   // SEE du dernier coup rendu déjà calculée (prises)
    int see = 0;

    Selecteur(EtatFil& e_, const Board& b_, int ply_, const Move& tt_, const Move& contre_, Menaces& men)
        : e(e_), b(b_), ply(ply_), tt(tt_), contre(contre_), menaces(men), prises(e_.tri[ply_]), calmes(e_.tri2[ply_]) {
        if (ply < MAX_PLY) { k1 = e.killers[ply][0]; k2 = e.killers[ply][1]; }
        // Génération par étapes : sans coup de table calme, d'abord les prises et promotions
        // seulement ; les coups calmes sont générés quand on y arrive (souvent jamais : coupure
        // sur le coup de table ou une prise). Un coup de table calme doit être validé contre la
        // liste complète : on génère alors tout d'emblée.
        // (Le coup de table ne porte que départ, arrivée et promotion : on lit l'échiquier.)
        // (Arrivée sur une pièce à soi : roque Chess960, « le roi prend sa tour » : coup calme.)
        const bool ttCalme = tt.from >= 0 && tt.promotion == NO_PIECE
            && (b.pieceOn[tt.to] == NO_PIECE || b.colorOn[tt.to] == b.sideToMove)
            && !(b.pieceOn[tt.from] == PAWN && (fileOf(tt.from) != fileOf(tt.to) || rankOf(tt.to) == 0 || rankOf(tt.to) == 7));
        std::vector<Move>& coups = e.coups[ply];
        prises.clear();
        calmes.clear();
        if (ttCalme) { generatePseudoMoves(b, coups); calmesGeneres = true; }
        else generatePseudoCaptures(b, coups);
        for (size_t k = 0; k < coups.size(); k++) {
            const Move& m = coups[k];
            if (tt.from >= 0 && sameMove(m, tt)) { ttTrouve = true; tt = m; continue; }
            if (m.captured != NO_PIECE || m.promotion == QUEEN) {
                const int valeur = (m.captured != NO_PIECE ? 7 * PIECE_VALUE[m.captured] : 0)
                                 + (m.promotion == QUEEN ? 7 * PIECE_VALUE[QUEEN] : 0) + histPrise(e, m) / 4;
                prises.emplace_back(valeur, m);
            } else if (m.promotion != NO_PIECE) {
                if (nSous < 32) sousIdx[nSous++] = (int)k;   // sous-promotions : tout à la fin
            } else {
                calmes.emplace_back(0, m);
            }
        }
    }

    // Coups calmes (hors promotions), générés à la première demande.
    void genererCalmes() {
        if (calmesGeneres) return;
        calmesGeneres = true;
        std::vector<Move>& tous = e.coups2[ply];
        generatePseudoMoves(b, tous);
        for (const Move& m : tous)
            if (m.captured == NO_PIECE && m.promotion == NO_PIECE && !(tt.from >= 0 && sameMove(m, tt)))
                calmes.emplace_back(0, m);
    }

    // Prochain coup, ou Move() (from = −1) à la fin. sauterCalmes : LMP a décidé d'ignorer les calmes.
    Move suivant(bool sauterCalmes) {
        seeConnue = false;
        for (;;) {
            switch (phase) {
            case 0:
                phase = 1;
                if (ttTrouve) return tt;
                break;
            case 1:   // bonnes prises (SEE ≥ 0) ; les perdantes sont mises de côté
                while (ip < prises.size()) {
                    const Move m = prendreCoup(prises, ip++);
                    const int s = b.see(m);
                    if (s >= 0) { seeConnue = true; see = s; return m; }
                    if (nMauvaises < 128) { mauvIdx[nMauvaises] = (int)ip - 1; mauvSee[nMauvaises++] = s; }
                }
                phase = 2;
                break;
            case 2:   // tueurs puis contre-coup, s'ils sont des coups calmes de la liste
                if (sauterCalmes) { phase = 4; break; }
                genererCalmes();
                while (specIndex < 3) {
                    const Move cible = specIndex == 0 ? k1 : specIndex == 1 ? k2 : contre;
                    specIndex++;
                    if (cible.from < 0) continue;
                    for (size_t j = 0; j < calmes.size(); j++)
                        if (sameMove(calmes[j].second, cible)) {
                            const Move m = calmes[j].second;
                            calmes[j] = calmes.back();
                            calmes.pop_back();
                            return m;
                        }
                }
                phase = 3;
                break;
            case 3:   // coups calmes, notés à la première demande
                if (sauterCalmes) { phase = 4; break; }
                genererCalmes();
                if (!calmesNotes) {
                    const Color c = b.sideToMove;
                    const Bitboard men = menaces.get();
                    for (auto& x : calmes) {
                        x.first = noteCalme(e, c, x.second, ply, men);
                        if (g_m.echecTri && echecDirect(b, x.second)) x.first += g_m.echecTri;
                    }
                    calmesNotes = true;
                }
                if (ic < calmes.size()) return prendreCoup(calmes, ic++);
                phase = 4;
                break;
            case 4:   // mauvaises prises, puis sous-promotions
                if (iMauvaises < nMauvaises) {
                    seeConnue = true;
                    see = mauvSee[iMauvaises];
                    return prises[mauvIdx[iMauvaises++]].second;
                }
                if (iSous < nSous) return e.coups[ply][sousIdx[iSous++]];
                return Move();
            }
        }
    }
};

// Évaluation statique du point de vue du camp au trait.
static inline int evalCamp(const Board& b) {
    return evaluate(b) * (b.sideToMove == WHITE ? 1 : -1);
}

// --------------------------------------------------------------------------------------------
// Quiescence : table de transposition, parades complètes en échec (pas de stand pat), prises
// et promotions en dame sinon, élagage futile et par la SEE.
// --------------------------------------------------------------------------------------------
static int quiescence(EtatFil& e, Board& b, int alpha, int beta, int ply) {
    e.noeuds++;
    if (timeUp(e) || ply >= MAX_TAMPON - 1) return evalCamp(b);
    const bool pv = beta - alpha > 1;
    const LectureTT slot = lireTT(b.hashKey);
    Move ttMove;
    if (slot.trouvee) {
        ttMove = slot.coup;
        const int t = scoreDepuisTT(slot.score, ply);
        if (!pv && ((slot.flag == TT_EXACT) || (slot.flag == TT_BETA && t >= beta) || (slot.flag == TT_ALPHA && t <= alpha)))
            return t;
    }
    const bool enEchec = b.inCheck(b.sideToMove);
    int meilleur, evalStat = -INF_SCORE;
    const int alphaInit = alpha;
    if (enEchec) {
        meilleur = -INF_SCORE;
    } else {
        evalStat = evalCamp(b);
        evalStat = corrigerEval(evalStat, correctionEval(e, b, indicesCorr(b)));
        meilleur = evalStat;
        if (slot.trouvee) {
            const int t = scoreDepuisTT(slot.score, ply);
            if (std::abs(t) < MATE_SCORE - MAX_PLY
                && (slot.flag == TT_EXACT || (slot.flag == TT_BETA && t > meilleur) || (slot.flag == TT_ALPHA && t < meilleur)))
                meilleur = t;
        }
        if (meilleur >= beta) {
            if (!slot.trouvee) ecrireTT(b.hashKey, 0, scoreVersTT(meilleur, ply), TT_BETA, Move());
            return meilleur;
        }
        if (meilleur > alpha) alpha = meilleur;
    }
    std::vector<Move>& coups = e.coups[ply];
    if (enEchec) generatePseudoMoves(b, coups);
    else generatePseudoCaptures(b, coups);
    // Tri : coup de table, prises (valeur ; SEE calculée seulement au moment de les choisir, les
    // perdantes passent après), parades calmes en échec (statistiques), prises perdantes. Même
    // ordre qu'un tri complet par trierCoups, avec une seule SEE par prise.
    std::vector<std::pair<int, Move>>& t = e.tri[ply];
    t.clear();
    for (const Move& m : coups) {
        int s;
        if (ttMove.from >= 0 && sameMove(m, ttMove)) s = 1 << 30;
        else if (m.captured != NO_PIECE || m.promotion == QUEEN)
            s = (1 << 28) + (m.captured != NO_PIECE ? 7 * PIECE_VALUE[m.captured] : 0)
              + (m.promotion == QUEEN ? 7 * PIECE_VALUE[QUEEN] : 0) + histPrise(e, m) / 4;
        else if (ply < MAX_PLY && sameMove(m, e.killers[ply][0])) s = (1 << 27) + 2;
        else if (ply < MAX_PLY && sameMove(m, e.killers[ply][1])) s = (1 << 27) + 1;
        else s = noteCalme(e, b.sideToMove, m, ply, 0);
        t.emplace_back(s, m);
    }
    const Color nous = b.sideToMove;
    const Bitboard clou = enEchec ? ~Bitboard(0) : t.empty() ? 0 : b.clouees(nous);
    Move meilleurCoup;
    int legaux = 0, calmesEchec = 0;
    int perdIdx[128], perdSee[128];   // prises perdantes : indices dans t (fixes avant i) et SEE
    int nPerdantes = 0, iPerdantes = 0;
    size_t i = 0;
    for (;;) {
        Move m;
        int see = 0;
        bool seeConnue = false;
        if (i < t.size()) {
            m = prendreCoup(t, i);
            const int note = t[i].first;
            i++;
            const bool estPrise = m.captured != NO_PIECE || m.promotion == QUEEN;
            if (estPrise && note < (1 << 30)) {
                see = b.see(m);
                seeConnue = true;
                if (see < 0) {
                    if (nPerdantes < 128) { perdIdx[nPerdantes] = (int)i - 1; perdSee[nPerdantes++] = see; }
                    continue;
                }
            }
        } else if (iPerdantes < nPerdantes) {
            see = perdSee[iPerdantes];
            seeConnue = true;
            m = t[perdIdx[iPerdantes++]].second;
        } else break;
        const bool prise = m.captured != NO_PIECE;
        if (!enEchec) {
            if (!prise && m.promotion != QUEEN) continue;
            // Futilité : même en gagnant la pièce, on reste sous alpha.
            if (actif(D_QS_FUT) && prise && evalStat + g_m.qsFut + PIECE_VALUE[m.captured] <= alpha && m.promotion == NO_PIECE) {
                meilleur = std::max(meilleur, evalStat + g_m.qsFut + PIECE_VALUE[m.captured]);
                continue;
            }
            if (actif(D_QS_SEE) && (seeConnue ? see : b.see(m)) < -g_m.qsSee) continue;
        } else if (!prise && m.promotion == NO_PIECE && meilleur > -MATE_SCORE + MAX_PLY && calmesEchec >= 2) {
            continue;   // en échec : au plus deux parades calmes une fois une parade sûre trouvée
        }
        Undo u;
        b.makeMove(m, u);
        prelireTT(b.hashKey);
        if (!legalSur(m, clou) && b.inCheck(nous)) { b.unmakeMove(m, u); continue; }
        legaux++;
        if (enEchec && !prise && m.promotion == NO_PIECE) calmesEchec++;
        const int v = -quiescence(e, b, -beta, -alpha, ply + 1);
        b.unmakeMove(m, u);
        if (arret()) return 0;
        if (v > meilleur) {
            meilleur = v;
            if (v > alpha) {
                meilleurCoup = m;
                if (v >= beta) break;
                alpha = v;
            }
        }
    }
    if (enEchec && legaux == 0) return -MATE_SCORE + ply;
    const TTFlag f = meilleur >= beta ? TT_BETA : (meilleur > alphaInit ? TT_EXACT : TT_ALPHA);
    ecrireTT(b.hashKey, 0, scoreVersTT(meilleur, ply), f, meilleurCoup);
    return meilleur;
}

// --------------------------------------------------------------------------------------------
// Recherche principale.
// --------------------------------------------------------------------------------------------
static int negamax(EtatFil& e, Board& b, int depth, int alpha, int beta, int ply, Move lastMove,
                    Move exclu, bool cut) {
    const bool pv = beta - alpha > 1;
    if (pv && ply < EtatFil::PV_MAX) e.pvLen[ply] = 0;   // variante vide tant qu'aucun coup n'améliore alpha
    if (depth <= 0) return quiescence(e, b, alpha, beta, ply);
    e.noeuds++;
    if (timeUp(e)) return 0;
    if (ply >= 1 && ply <= MAX_TAMPON + 2) e.pileCoups[ply - 1] = lastMove;
    if (ply + 2 < MAX_TAMPON + 4) e.coupuresPile[ply + 2] = 0;
    if (ply <= 1) e.doublesPile[ply] = 0;     // nombre d'extensions doubles sur le chemin
    if (ply >= MAX_TAMPON - 1) return evalCamp(b);
    if (ply > 0) {
        if (isRepetitionDraw(e, b) || b.halfmoveClock >= 100) return 0;
        // Option Cuckoo : si le camp au trait peut forcer une répétition, la note vaut au moins nulle.
        if (g_m.cuckoo && alpha < 0 && repetitionEvitable(e, b, ply)) {
            alpha = 0;
            if (alpha >= beta) return alpha;
        }
        // Distance au mat : inutile de chercher plus loin qu'un mat déjà trouvé plus court.
        alpha = std::max(alpha, -MATE_SCORE + ply);
        beta = std::min(beta, MATE_SCORE - ply - 1);
        if (alpha >= beta) return alpha;
    }
    const int alphaInit = alpha;
    const bool exclusion = exclu.from >= 0;

    // Table de transposition
    const LectureTT slot = exclusion ? LectureTT() : lireTT(b.hashKey);
    const Move ttMove = slot.trouvee ? slot.coup : Move();
    const bool aTT = slot.trouvee && ttMove.from >= 0;
    const int ttNote = slot.trouvee ? scoreDepuisTT(slot.score, ply) : 0;
    const bool ttPrise = aTT && b.pieceOn[ttMove.to] != NO_PIECE && b.colorOn[ttMove.to] != b.sideToMove;
    // Option TTPrudence (Stockfish, Halogen) : pas de coupure par la table près de la règle des
    // 50 coups ni dans une position déjà vue, où la note enregistrée ignore la nulle possible.
    const auto prudence = [&]() { return g_m.ttPrudence && (b.halfmoveClock >= 96 || dejaVue(e, b)); };
    if (!pv && slot.trouvee && slot.depth >= depth
        && ((slot.flag == TT_EXACT) || (slot.flag == TT_BETA && ttNote >= beta) || (slot.flag == TT_ALPHA && ttNote <= alpha))
        && !prudence())
        return ttNote;
    // Option TTGenMarge (Halogen, d'après Stockfish) : borne basse un peu moins profonde, mais très
    // au-dessus de beta : on coupe quand même.
    if (g_m.ttGenMarge && !pv && ply > 0 && slot.trouvee && slot.flag == TT_BETA
        && slot.depth >= depth - g_m.ttGenProf && ttNote >= beta + g_m.ttGenMarge
        && ttNote < MATE_SCORE - MAX_PLY && !prudence())
        return beta + g_m.ttGenMarge;

    // Tables de finales
    if (!exclusion && ply > 0 && b.halfmoveClock == 0 && syzygy::piecesMax() > 0
        && popCount(b.allOccupied) <= std::min(syzygy::piecesMax(), g_m.tbLimite)) {
        int wdl;
        if (syzygy::sonderWdl(b, wdl)) {
            e.tbHits++;
            const int note = wdl == 2 ? syzygy::SCORE_TB : wdl == -2 ? -syzygy::SCORE_TB : wdl;
            const TTFlag f = wdl == 2 ? TT_BETA : wdl == -2 ? TT_ALPHA : TT_EXACT;
            if (f == TT_EXACT || (f == TT_BETA && note >= beta) || (f == TT_ALPHA && note <= alpha)) {
                ecrireTT(b.hashKey, std::min(depth + 6, MAX_PLY - 1), scoreVersTT(note, ply), f, Move());
                return note;
            }
        }
    }

    // Évaluation statique, corrigée par la note de table quand elle borne mieux.
    const bool enEchec = b.inCheck(b.sideToMove);
    constexpr int AUCUNE = -INF_SCORE;
    int evalStat = AUCUNE, evalNote = AUCUNE;
    IndicesCorr ixCorr{};
    if (!enEchec) {
        if (exclusion) evalStat = e.evalPile[ply];   // déjà corrigée par le nœud parent
        else {
            evalStat = evalCamp(b);
            // Historiques de correction (structure de pions, pièces mineures, pièces).
            ixCorr = indicesCorr(b);
            evalStat = corrigerEval(evalStat, correctionEval(e, b, ixCorr));
        }
        evalNote = evalStat;
        if (slot.trouvee && std::abs(ttNote) < MATE_SCORE - MAX_PLY
            && (slot.flag == TT_EXACT || (slot.flag == TT_BETA && ttNote > evalStat) || (slot.flag == TT_ALPHA && ttNote < evalStat)))
            evalNote = ttNote;
    }
    if (ply <= MAX_TAMPON + 1) e.evalPile[ply] = evalStat;
    // « improving » : l'évaluation a monté depuis notre coup précédent.
    bool ameliore = false;
    if (!enEchec && ply >= 2) {
        if (e.evalPile[ply - 2] != AUCUNE) ameliore = evalStat > e.evalPile[ply - 2];
        else if (ply >= 4 && e.evalPile[ply - 4] != AUCUNE) ameliore = evalStat > e.evalPile[ply - 4];
        else ameliore = true;
    }

    // Ajustement a posteriori (Stockfish, « hindsight ») : le parent nous a beaucoup réduits ; si
    // l'adversaire ne s'est pas dégradé, on rend un niveau ; si les deux évaluations statiques
    // sont confortables pour les deux camps, la position est calme : un niveau de moins.
    if (!enEchec && !exclusion && ply >= 1 && ply <= MAX_TAMPON + 1
        && e.evalPile[ply - 1] != AUCUNE && evalStat != AUCUNE) {
        const int red = e.reducPile[ply];
        const bool adversaireDegrade = evalStat > -e.evalPile[ply - 1];
        if (red >= 3 && !adversaireDegrade) depth++;
        else if (red >= 2 && depth >= 2 && evalStat + e.evalPile[ply - 1] > g_m.postMarge) depth--;
    }

    const bool horsMat = beta < MATE_SCORE - MAX_PLY && alpha > -MATE_SCORE + MAX_PLY;
    if (!pv && !enEchec && !exclusion && horsMat) {
        // Razoring : très loin sous alpha, la quiescence décide.
        if (actif(D_RAZ) && evalNote < alpha - g_m.razBase - g_m.razPente * depth * depth) {
            const int v = quiescence(e, b, alpha - 1, alpha, ply);
            if (v < alpha) return v;
        }
        // Élagage futile inversé.
        if (actif(D_RFP) && depth <= g_m.rfpProf && evalNote - g_m.rfpMarge * depth + (ameliore ? g_m.rfpMarge / 3 : 0) >= beta
            && evalNote < MATE_SCORE - MAX_PLY)
            return beta + (evalNote - beta) / 3;
        // Coup nul : seulement dans un nœud cut, si l'éval dépasse beta (avec une marge à faible
        // profondeur), et jamais deux fois de suite ni sans pièces.
        if (actif(D_NUL) && (cut || !actif(D_NUL_CUT)) && lastMove.from >= 0 && evalNote >= beta && ply >= e.nulMinPly
            && evalStat >= beta - g_m.nulPente * depth + g_m.nulBase
            && hasNonPawnMaterial(b, b.sideToMove)) {
            const int R = std::min((evalNote - beta) / g_m.nulDiv, 6) + depth / 3 + 4;
            Board::NullUndo nu;
            b.makeNullMove(nu);
            e.chemin.push_back(b.hashKey);
            const int v = -negamax(e, b, depth - R, -beta, -beta + 1, ply + 1, Move(), Move(), false);
            e.chemin.pop_back();
            b.unmakeNullMove(nu);
            if (arret()) return 0;
            if (v >= beta && v < MATE_SCORE - MAX_PLY) {
                // Option NulVerif (Stockfish) : à grande profondeur, on vérifie la coupure par une
                // recherche sans coup nul pour nous sur les premiers niveaux (zugzwang).
                if (!g_m.nulVerif || depth < g_m.nulVerif || e.nulMinPly) return v;
                e.nulMinPly = ply + 3 * (depth - R) / 4;
                const int w = negamax(e, b, depth - R, beta - 1, beta, ply, lastMove, Move(), false);
                e.nulMinPly = 0;
                if (arret()) return 0;
                if (w >= beta) return v;
            }
        }
    }

    // Réduction itérative interne : sans coup de table, un nœud PV ou cut profond est cherché
    // moins profond (le tri y est aveugle).
    if (actif(D_IIR) && !aTT && !exclusion && (pv || cut) && depth >= g_m.iirProf) depth -= (cut && !pv) ? 2 : 1;
    if (depth <= 0) return quiescence(e, b, alpha, beta, ply);

    // ProbCut : une prise qui, à profondeur − 4, dépasse nettement beta suffit.
    const int probBeta = beta + g_m.probMarge - (ameliore ? g_m.probMarge / 4 : 0);
    if (actif(D_PROBCUT) && !pv && !enEchec && !exclusion && depth >= 5 && horsMat
        && !(slot.trouvee && slot.depth >= depth - 3 && ttNote < probBeta)) {
        std::vector<Move>& prises = e.coups[ply];
        generatePseudoCaptures(b, prises);
        trierCoups(e, b, prises, ply, ttMove, 0);
        std::vector<std::pair<int, Move>>& t = e.tri[ply];
        const Color nous = b.sideToMove;
        const Bitboard clou = b.clouees(nous);
        for (size_t i = 0; i < t.size(); i++) {
            const Move m = prendreCoup(t, i);
            if (m.captured == NO_PIECE || b.see(m) < probBeta - evalStat) continue;
            Undo u;
            b.makeMove(m, u);
            prelireTT(b.hashKey);
            if (!legalSur(m, clou) && b.inCheck(nous)) { b.unmakeMove(m, u); continue; }
            e.chemin.push_back(b.hashKey);
            int v = -quiescence(e, b, -probBeta, -probBeta + 1, ply + 1);
            if (v >= probBeta && !arret()) v = -negamax(e, b, depth - 4, -probBeta, -probBeta + 1, ply + 1, m, Move(), !cut);
            e.chemin.pop_back();
            b.unmakeMove(m, u);
            if (arret()) return 0;
            if (v >= probBeta) {
                ecrireTT(b.hashKey, depth - 3, scoreVersTT(v, ply), TT_BETA, m);
                return v - (probBeta - beta);
            }
        }
    }

    // Extensions singulières, décidées avant de générer les coups (la recherche d'exclusion
    // réutilise les tampons de ce niveau) : le coup de table est-il seul à tenir ?
    int extTT = 0;
    if (actif(D_SING) && ply > 0 && ply < 2 * e.profRacine && !exclusion && aTT && depth >= g_m.singProf
        && slot.depth >= depth - 3 && slot.flag != TT_ALPHA && std::abs(ttNote) < MATE_SCORE - MAX_PLY) {
        const int sBeta = ttNote - g_m.singMarge * depth / 16;
        const int v = negamax(e, b, (depth - 1) / 2, sBeta - 1, sBeta, ply, lastMove, ttMove, cut);
        if (arret()) return 0;
        if (v < sBeta) {
            extTT = 1;
            // Extension double, limitée sur le chemin : sans limite, chaque extension double
            // ajoute un niveau et la recherche peut exploser (vu à profondeur fixe sans RFP).
            if (!pv && v < sBeta && ply < MAX_TAMPON + 2 && e.doublesPile[ply] < g_m.doubleMax) extTT = 2;
        } else if (sBeta >= beta) {
            return sBeta;                           // plusieurs coups tiennent : coupure
        } else if (ttNote >= beta) {
            extTT = -2;
        } else if (cut) {
            extTT = -1;
        }
    }

    // Coups
    Menaces menaces(b);
    Move contre;
    if (lastMove.from >= 0) contre = e.refutations[lastMove.piece][lastMove.to];
    Selecteur sel(e, b, ply, aTT ? ttMove : Move(), contre, menaces);
    const Color nous = b.sideToMove;
    const Bitboard clou = enEchec ? ~Bitboard(0) : b.clouees(nous);
    const bool pieces = hasNonPawnMaterial(b, nous);
    Move calmes[64], prises[32];
    int nCalmes = 0, nPrises = 0;
    int meilleur = -INF_SCORE, nCoups = 0;
    Move meilleurCoup;
    bool sauterCalmes = false;
    // LMP : (base + pente × prof² / 100), réduit de lmpSansAmel % quand l'éval n'améliore pas.
    // (La formule de Stockfish, (3 + prof²) / (2 − improving), s'est révélée bien trop agressive.)
    const int lmpBrut = g_m.lmpBase + g_m.lmpPente * depth * depth / 100;
    const int limiteLmp = ameliore ? lmpBrut : std::max(1, lmpBrut * g_m.lmpSansAmel / 100);

    for (;;) {
        const Move m = sel.suivant(sauterCalmes);
        if (m.from < 0) break;
        if (exclusion && sameMove(m, exclu)) continue;
        const bool prise = m.captured != NO_PIECE;
        const bool calme = !prise && m.promotion == NO_PIECE;
        if (calme && sauterCalmes) continue;
        // SEE avant de jouer (lue sur la position de départ), seulement si un élagage peut s'en
        // servir : prises, ou coups calmes près des feuilles.
        const bool elagable = ply > 0 && meilleur > -MATE_SCORE + MAX_PLY && pieces;
        const int lmrEstime = std::max(0, depth - 1 - g_lmr[std::min(depth, MAX_PLY)][std::min(nCoups + 1, 63)] / 100);
        const int see = !(elagable && (!calme || lmrEstime <= 8)) ? 0 : sel.seeConnue ? sel.see : b.see(m);
        // Note statistique d'un coup calme (tri, élagages, LMR), lue avant de jouer le coup.
        const int hCalme = calme ? noteLmr(e, nous, m, ply, menaces.get()) : 0;
        Undo u;
        b.makeMove(m, u);
        prelireTT(b.hashKey);
        if (!legalSur(m, clou) && b.inCheck(nous)) { b.unmakeMove(m, u); continue; }
        const bool echec = b.inCheck(b.sideToMove);
        nCoups++;

        // Profondeur réduite estimée, pour les élagages.
        int r100 = g_lmr[std::min(depth, MAX_PLY)][std::min(nCoups, 63)];
        const int lmrProf = std::max(0, depth - 1 - r100 / 100);

        // Élagages près des feuilles (un coup sûr déjà trouvé, matériel autre que les pions)
        if (ply > 0 && meilleur > -MATE_SCORE + MAX_PLY && pieces) {
            if (actif(D_LMP) && nCoups >= limiteLmp) sauterCalmes = true;
            bool couper = false;
            if (prise || echec || !calme) {
                const int fut = evalStat == AUCUNE ? 0
                              : evalStat + g_m.futPrise + g_m.futPrisePente * lmrProf + PIECE_VALUE[m.captured == NO_PIECE ? PAWN : m.captured] + histPrise(e, m) / 32;
                if (actif(D_FUT_PRISE) && prise && !echec && lmrProf < 7 && evalStat != AUCUNE && fut <= alpha) {
                    couper = true;
                    // Le coup élagué valait au plus fut : la borne renvoyée (et écrite dans la
                    // table) doit en tenir compte, sinon elle serait trop basse.
                    if (meilleur < fut && std::abs(fut) < MATE_SCORE - MAX_PLY) meilleur = fut;
                }
                else if (actif(D_SEE) && see < -g_m.seePrise * depth)
                    couper = true;
            } else {
                const int h = hCalme;
                // (Pas d'élagage par l'historique : −50 puis −38 Elo chez nous, abandonné.)
                if (actif(D_FUT_CALME) && !enEchec && lmrProf < 12 && evalStat != AUCUNE
                         && evalStat + g_m.futBase + g_m.futPente * lmrProf + h / 256 <= alpha) {
                    couper = true;
                    const int fut = evalStat + g_m.futBase + g_m.futPente * lmrProf + h / 256;
                    if (meilleur < fut && std::abs(fut) < MATE_SCORE - MAX_PLY) meilleur = fut;
                }
                else if (actif(D_SEE) && see < -g_m.seeCalme * lmrProf * lmrProf)
                    couper = true;
            }
            if (couper) { b.unmakeMove(m, u); continue; }
        }

        int ext = (aTT && sameMove(m, ttMove)) ? extTT : 0;
        const int nouvelleProf = depth - 1 + ext;
        if (ply + 1 < MAX_TAMPON + 2) e.doublesPile[ply + 1] = (uint8_t)(e.doublesPile[ply] + (ext >= 2 ? 1 : 0));
        e.chemin.push_back(b.hashKey);

        int v;
        if (actif(D_LMR) && depth >= 2 && nCoups > 1 + (pv ? 1 : 0)) {
            // LMR continue
            if (cut) r100 += g_m.lmrCut;
            if (pv) r100 -= g_m.lmrPv;
            if (!ameliore) r100 += g_m.lmrAmeliore;
            if (ttPrise && calme) r100 += g_m.lmrTtPrise;
            if (e.coupuresPile[ply + 1] > 2) r100 += g_m.lmrCoupures;
            if (echec) r100 -= g_m.lmrEchec;
            const int stat = calme ? hCalme - g_m.lmrDecal
                                   : 7 * PIECE_VALUE[m.captured == NO_PIECE ? PAWN : m.captured] + histPrise(e, m) - g_m.lmrDecal;
            if (actif(D_LMR_STATS)) r100 -= stat / g_m.lmrDiv;
            // (Pas de prolongation au-delà de nouvelleProf : essayée, elle faisait exploser l'arbre.)
            const int profReduite = std::max(1, std::min(nouvelleProf - r100 / 100, nouvelleProf));
            if (ply + 1 < MAX_TAMPON + 4) e.reducPile[ply + 1] = (uint8_t)std::clamp(nouvelleProf - profReduite, 0, 255);
            v = -negamax(e, b, profReduite, -alpha - 1, -alpha, ply + 1, m, Move(), true);
            if (ply + 1 < MAX_TAMPON + 4) e.reducPile[ply + 1] = 0;
            if (v > alpha && profReduite < nouvelleProf && !arret()) {
                int np = nouvelleProf;
                // Re-recherche un niveau moins profonde si le coup dépasse à peine le meilleur.
                if (actif(D_PLUS) && v < meilleur + 9) np--;
                if (np > profReduite)
                    v = -negamax(e, b, np, -alpha - 1, -alpha, ply + 1, m, Move(), !cut);
            }
        } else if (!pv || nCoups > 1) {
            v = -negamax(e, b, nouvelleProf, -alpha - 1, -alpha, ply + 1, m, Move(), !cut);
        } else {
            v = alpha + 1;   // premier coup d'un nœud PV : fenêtre complète ci-dessous
        }
        if (pv && (nCoups == 1 || v > alpha) && !arret())
            v = -negamax(e, b, nouvelleProf, -beta, -alpha, ply + 1, m, Move(), false);

        e.chemin.pop_back();
        b.unmakeMove(m, u);
        if (arret()) return 0;

        if (v > meilleur) {
            meilleur = v;
            if (v > alpha) {
                meilleurCoup = m;
                // Variante principale : ce coup, puis celle de l'enfant (cherché en fenêtre
                // complète : à un nœud PV, un coup qui bat alpha est toujours recherché ainsi).
                if (pv && ply < EtatFil::PV_MAX) {
                    e.pvTab[ply][0] = m;
                    int n = (ply + 1 < EtatFil::PV_MAX) ? e.pvLen[ply + 1] : 0;
                    n = std::min(n, EtatFil::PV_MAX - 1);
                    for (int k = 0; k < n; k++) e.pvTab[ply][k + 1] = e.pvTab[ply + 1][k];
                    e.pvLen[ply] = n + 1;
                }
                if (v >= beta) {
                    if (ply < MAX_TAMPON + 4 && e.coupuresPile[ply] < 255) e.coupuresPile[ply]++;
                    e.statCoupures++;
                    if (nCoups == 1) e.statPremier++;
                    e.statRangs += (uint64_t)(nCoups - 1);
                    break;
                }
                alpha = v;
            }
        }
        if (!sameMove(m, meilleurCoup)) {
            if (calme && nCalmes < 64) calmes[nCalmes++] = m;
            else if (prise && nPrises < 32) prises[nPrises++] = m;
        }
    }

    if (nCoups == 0) return exclusion ? alpha : (enEchec ? -MATE_SCORE + ply : 0);

    // Statistiques : récompense au meilleur coup, pénalité aux autres coups essayés.
    if (meilleurCoup.from >= 0) {
        const int bo = histBonus(depth + (meilleur > beta + 80 ? 1 : 0)), ma = histMalus(depth);
        if (meilleurCoup.captured == NO_PIECE && meilleurCoup.promotion == NO_PIECE) {
            if (meilleur >= beta && ply < MAX_PLY) {
                if (!sameMove(meilleurCoup, e.killers[ply][0])) {
                    e.killers[ply][1] = e.killers[ply][0];
                    e.killers[ply][0] = meilleurCoup;
                }
                if (lastMove.from >= 0) e.refutations[lastMove.piece][lastMove.to] = meilleurCoup;
            }
            majCalme(e, nous, meilleurCoup, ply, menaces.get(), bo);
            for (int k = 0; k < nCalmes; k++) majCalme(e, nous, calmes[k], ply, menaces.get(), -ma);
        } else {
            majCapHist(histPrise(e, meilleurCoup), bo);
        }
        for (int k = 0; k < nPrises; k++) majCapHist(histPrise(e, prises[k]), -ma);
    } else if (lastMove.from >= 0 && lastMove.captured == NO_PIECE && lastMove.promotion == NO_PIECE && ply >= 1) {
        // Échec bas : le coup adverse qui nous a menés ici était bon pour lui.
        const Color eux = (Color)(1 - nous);
        majCapHist(e.statPrinc[eux][0][0][lastMove.from][lastMove.to], histBonus(depth) / 2);
    }

    // Option CoupureDouce (Stockfish) : une coupure bêta est ramenée vers beta, d'autant moins que
    // la recherche est profonde.
    if (g_m.coupureDouce && meilleur > beta && std::abs(meilleur) < MATE_SCORE - MAX_PLY
        && std::abs(alpha) < MATE_SCORE - MAX_PLY)
        meilleur = (meilleur * depth + beta) / (depth + 1);
    if (exclusion) return meilleur;
    const TTFlag f = meilleur >= beta ? TT_BETA : (meilleur > alphaInit ? TT_EXACT : TT_ALPHA);
    // Correction : apprendre l'écart entre la note trouvée et l'évaluation statique corrigée
    // (pas si le meilleur coup est une prise, ni si la borne ne dit rien de l'écart).
    if (!enEchec && evalStat != AUCUNE && std::abs(meilleur) < MATE_SCORE - MAX_PLY
        && !(meilleurCoup.from >= 0 && meilleurCoup.captured != NO_PIECE)
        && !(f == TT_ALPHA && meilleur >= evalStat) && !(f == TT_BETA && meilleur <= evalStat)) {
        const int bonus = std::clamp((meilleur - evalStat) * depth / 8, -256, 256);
        majCorr(e.corrPions[nous][ixCorr.pions], bonus);
        majCorr(e.corrMineures[nous][ixCorr.mineures], bonus);
        majCorr(e.corrNonPions[WHITE][nous][ixCorr.nonPions[WHITE]], bonus);
        majCorr(e.corrNonPions[BLACK][nous][ixCorr.nonPions[BLACK]], bonus);
    }
    ecrireTT(b.hashKey, depth, scoreVersTT(meilleur, ply), f, meilleurCoup);
    return meilleur;
}
