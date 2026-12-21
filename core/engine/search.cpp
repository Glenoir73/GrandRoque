// SPDX-License-Identifier: GPL-3.0-or-later
#include "search.h"
#include "syzygy.h"
#include "nnue.h"
#include "eval.h"
#include "memoire.h"
#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <atomic>
#include <memory>
#include <thread>

constexpr int MAX_PLY = 64;

// Reverse Futility Pruning : profondeur maximale et marge par unite de profondeur.
// La marge doit rester genereuse : elle represente ce qu'on accepte de "perdre" tout en
// restant confiant que la position depasse beta.

// Delta pruning (quiescence) : marge de securite au-dela de la valeur de la piece capturee.
// Genereuse, car une capture peut ouvrir des suites que le gain immediat ne reflete pas.

// Marges exprimées en centipions (voir MargesRecherche dans search.h). Réglables à la volée
// (options UCI Nnue*) pour les affiner par des matchs.
static MargesRecherche g_m;
static uint32_t g_generationTT = 1;   // change à chaque initTranspositionTable (nouvelle partie)

MargesRecherche margesRecherche() { return g_m; }
void definirMargesRecherche(const MargesRecherche& m) { g_m = m; }

const ParamReglable* parametresReglables(int& nombre) {
    static const ParamReglable t[] = {
        {"Aspiration", &MargesRecherche::aspiration,  5, 200},
        {"AspCroissance", &MargesRecherche::aspCroissance, 0, 400},
        {"TempsCoups", &MargesRecherche::tempsCoups, 5, 100},
        {"TempsInc", &MargesRecherche::tempsInc, 0, 100},
        {"TempsDur", &MargesRecherche::tempsDur, 100, 1000},
        {"TempsProchaine", &MargesRecherche::tempsProchaine, 10, 150},
        {"TempsStab0", &MargesRecherche::tempsStab0, 50, 400},
        {"TempsStab1", &MargesRecherche::tempsStab1, 50, 400},
        {"TempsStab2", &MargesRecherche::tempsStab2, 30, 300},
        {"TempsStab3", &MargesRecherche::tempsStab3, 30, 300},
        {"TempsStab4", &MargesRecherche::tempsStab4, 20, 300},
        {"TempsPartBase", &MargesRecherche::tempsPartBase, 100, 250},
        {"TempsPartPente", &MargesRecherche::tempsPartPente, 50, 300},
        {"TempsScoreDiv", &MargesRecherche::tempsScoreDiv, 50, 1000},
        {"TempsScoreMin", &MargesRecherche::tempsScoreMin, 50, 100},
        {"TempsScoreMax", &MargesRecherche::tempsScoreMax, 100, 300},
        {"Desactiver", &MargesRecherche::desactiver, 0, 131071},
        {"RfpMarge", &MargesRecherche::rfpMarge, 0, 400},
        {"RfpProf", &MargesRecherche::rfpProf, 1, 16},
        {"RazBase", &MargesRecherche::razBase, 0, 2000},
        {"RazPente", &MargesRecherche::razPente, 0, 1000},
        {"NulBase", &MargesRecherche::nulBase, -500, 1000},
        {"NulPente", &MargesRecherche::nulPente, 0, 100},
        {"NulDiv", &MargesRecherche::nulDiv, 50, 1000},
        {"NulVerif", &MargesRecherche::nulVerif, 0, 40},
        {"IirProf", &MargesRecherche::iirProf, 2, 20},
        {"LmpBase", &MargesRecherche::lmpBase, 1, 30},
        {"LmpPente", &MargesRecherche::lmpPente, 20, 400},
        {"LmpSansAmel", &MargesRecherche::lmpSansAmel, 30, 100},
        {"ProbMarge", &MargesRecherche::probMarge, 50, 600},
        {"FutPrise", &MargesRecherche::futPrise, 0, 1000},
        {"FutPrisePente", &MargesRecherche::futPrisePente, 0, 600},
        {"SeePrise", &MargesRecherche::seePrise, 0, 600},
        {"SeeCalme", &MargesRecherche::seeCalme, 0, 200},
        {"FutBase", &MargesRecherche::futBase, 0, 600},
        {"FutPente", &MargesRecherche::futPente, 0, 400},
        {"SingProf", &MargesRecherche::singProf, 3, 16},
        {"SingMarge", &MargesRecherche::singMarge, 0, 128},
        {"DoubleMax", &MargesRecherche::doubleMax, 0, 20},
        {"LmrCut", &MargesRecherche::lmrCut, 0, 400},
        {"LmrPv", &MargesRecherche::lmrPv, 0, 400},
        {"LmrAmeliore", &MargesRecherche::lmrAmeliore, 0, 300},
        {"LmrTtPrise", &MargesRecherche::lmrTtPrise, 0, 300},
        {"LmrCoupures", &MargesRecherche::lmrCoupures, 0, 300},
        {"LmrEchec", &MargesRecherche::lmrEchec, 0, 300},
        {"LmrDecal", &MargesRecherche::lmrDecal, -16000, 16000},
        {"LmrDiv", &MargesRecherche::lmrDiv, 20, 1000},
        {"PostMarge", &MargesRecherche::postMarge, 0, 1000},
        {"HistBonus", &MargesRecherche::histBonus, 10, 1000},
        {"HistBonusMax", &MargesRecherche::histBonusMax, 100, 8000},
        {"HistMalus", &MargesRecherche::histMalus, 10, 1000},
        {"HistMalusMax", &MargesRecherche::histMalusMax, 100, 8000},
        {"EchecTri", &MargesRecherche::echecTri, 0, 30000},
        {"QsFut", &MargesRecherche::qsFut, 0, 600},
        {"QsSee", &MargesRecherche::qsSee, -200, 400},
        {"Cuckoo", &MargesRecherche::cuckoo, 0, 1},
        {"TTGenMarge", &MargesRecherche::ttGenMarge, 0, 2000},
        {"TTGenProf", &MargesRecherche::ttGenProf, 1, 10},
        {"TTPrudence", &MargesRecherche::ttPrudence, 0, 1},
        {"CoupureDouce", &MargesRecherche::coupureDouce, 0, 1},
    };
    nombre = (int)(sizeof(t) / sizeof(t[0]));
    return t;
}

// Réduction de base de la LMR, en CENTIÈMES de niveau, selon la profondeur et le rang du coup :
// r = 0,72 + ln(profondeur) × ln(rang) / 2,09 (réglage SPSA de novembre 2026). Les ajustements de
// recherche.inc s'y ajoutent en centièmes ; la somme n'est tronquée en niveaux qu'à la fin.
static int g_lmr[MAX_PLY + 1][64];
static bool g_lmrPret = false;
static void initLmr() {
    for (int d = 1; d <= MAX_PLY; d++)
        for (int m = 1; m < 64; m++)
            g_lmr[d][m] = (int)(100.0 * (72 / 100.0 + std::log((double)d) * std::log((double)m) / (209 / 100.0)));
    g_lmrPret = true;
}

// ============================================================================================
// État propre à UN fil de recherche. Plusieurs fils (Lazy SMP, voir searchBestMove) cherchent
// la même position en parallèle : chacun a ses tampons, ses heuristiques de tri et son chemin ;
// seule la table de transposition est partagée. L'état est passé explicitement aux fonctions
// de recherche (plus rapide qu'une variable locale au fil, consultée à chaque nœud).
// ============================================================================================
constexpr int MAX_TAMPON = 192;
// Numéro de partie : incrémenté à chaque nouvelle partie, il dit aux fils que leurs historiques
// conservés d'un coup à l'autre viennent d'une autre partie.
static std::atomic<unsigned> g_numeroPartie{0};
void oublierHistoriques() { g_numeroPartie.fetch_add(1, std::memory_order_relaxed); }

struct EtatFil {
    // Tampons de coups, un par niveau de l'arbre, réutilisés d'un nœud à l'autre : la recherche
    // n'alloue plus de mémoire à chaque position.
    std::vector<Move> coups[MAX_TAMPON];
    std::vector<std::pair<int, Move>> tri[MAX_TAMPON];
    std::vector<std::pair<int, Move>> tri2[MAX_TAMPON];   // coups calmes (tri par étapes)
    std::vector<Move> coups2[MAX_TAMPON];                 // génération complète différée
    // Variante principale (tableau triangulaire) : pvTab[ply][0..pvLen[ply]) = meilleure suite
    // trouvée depuis le niveau ply. Remplie aux seuls nœuds PV, quand un coup améliore alpha ;
    // ne change aucune décision de la recherche (affichage « info … pv », données d'entraînement).
    static constexpr int PV_MAX = 64;
    Move pvTab[PV_MAX][PV_MAX];
    int pvLen[PV_MAX] = {};
    uint8_t reducPile[MAX_TAMPON + 4];   // réduction (en niveaux) du coup qui a mené à chaque niveau
    int nulMinPly = 0;                    // vérification du coup nul : pas de coup nul avant ce niveau
    uint64_t noeuds = 0;
    // Copie de noeuds publiée régulièrement, lisible par le fil principal pendant la recherche.
    std::atomic<uint64_t> noeudsPublies{0};
    Move killers[MAX_PLY][2];
    // Historique des captures : [pièce qui prend][case d'arrivée][pièce prise],
    // borné à ±CAP_MAX par une mise à jour « à gravité ».
    int16_t capHist[PIECE_NB][SQ_NB][PIECE_NB];
    // Historique principal à gravité [camp][départ menacé][arrivée menacée][départ][arrivée] et
    // continuation à 1, 2, 4 et 6 demi-coups (statCont, indices 0 à 3).
    int16_t statPrinc[COLOR_NB][2][2][SQ_NB][SQ_NB];
    // Correction de l'évaluation : [camp au trait][empreinte] ; nonPions : [camp des pièces][camp au trait][empreinte].
    static constexpr int CORR_TAILLE = 16384;
    int16_t corrPions[COLOR_NB][CORR_TAILLE];
    int16_t corrMineures[COLOR_NB][CORR_TAILLE];
    int16_t corrNonPions[COLOR_NB][COLOR_NB][CORR_TAILLE];
    int16_t statCont[4][COLOR_NB][PIECE_NB][SQ_NB][PIECE_NB][SQ_NB];
    Move pileCoups[MAX_TAMPON + 2];   // coup joué depuis chaque niveau de la branche courante
    // Statistiques de tri (bench) : coupures bêta, dont au premier coup, et somme des rangs.
    uint64_t statCoupures = 0, statPremier = 0, statRangs = 0;
    uint64_t statCalmes = 0, statCalmesPremier = 0, statCalmesRangs = 0;
    unsigned partieVue = ~0u;    // numéro de partie (oublierHistoriques) des historiques en mémoire
    // Nœuds cumulés à la fin de chaque itération terminée (bench : facteur de branchement effectif).
    uint64_t noeudsIter[MAX_PLY + 1] = {};
    uint64_t tbHits = 0;         // positions résolues par les tables de finales
    int profRacine = MAX_PLY;    // profondeur de l'itération en cours (limite des extensions)
    int evalPile[MAX_TAMPON + 2];    // évaluation statique (corrigée) par niveau ; −INF_SCORE en échec
    uint8_t coupuresPile[MAX_TAMPON + 4] = {};   // coupures des nœuds de chaque niveau (LMR)
    uint8_t doublesPile[MAX_TAMPON + 2] = {};   // doubles extensions sur la branche
    // Countermove : pour chaque coup adverse (pièce, case d'arrivée), le coup qui l'a réfuté.
    Move refutations[PIECE_NB][SQ_NB];
    // Hachages des positions rencontrées : partie réelle, puis chemin de recherche courant.
    std::vector<uint64_t> chemin;
    // Indice, dans chemin, de la position RACINE : ce qui précède est la partie réellement jouée.
    size_t indiceRacine = 0;
    // Pile d'accumulateurs NNUE de ce fil.
    void* pileNnue = nnue::nouvellePile();
    EtatFil() = default;
    EtatFil(const EtatFil&) = delete;
    EtatFil& operator=(const EtatFil&) = delete;
    ~EtatFil() { nnue::libererPile(pileNnue); }

    void preparer(const Board& b, const std::vector<uint64_t>& partie) {
        noeuds = 0;
        std::memset(noeudsIter, 0, sizeof(noeudsIter));
        noeudsPublies.store(0, std::memory_order_relaxed);
        chemin = partie;
        if (chemin.empty() || chemin.back() != b.hashKey) chemin.push_back(b.hashKey);
        indiceRacine = chemin.size() - 1;
        const unsigned numPartie = g_numeroPartie.load(std::memory_order_relaxed);
        if (partieVue == numPartie) {
            // Même partie : on garde ce qu'ont appris les recherches précédentes. L'historique des
            // prises est atténué de moitié (les prises changent vite) ; les historiques des coups
            // calmes et les corrections sont gardés tels quels.
            int16_t* c = &capHist[0][0][0];
            for (size_t i = 0; i < sizeof(capHist) / sizeof(int16_t); i++) c[i] = (int16_t)(c[i] * 8 / 16);
        } else {
            std::memset(capHist, 0, sizeof(capHist));
            std::memset(statPrinc, 0, sizeof(statPrinc));
            std::memset(corrPions, 0, sizeof(corrPions));
            std::memset(corrMineures, 0, sizeof(corrMineures));
            std::memset(corrNonPions, 0, sizeof(corrNonPions));
            std::memset(statCont, 0, sizeof(statCont));
            for (int p = 0; p < PIECE_NB; p++) for (int q = 0; q < SQ_NB; q++) refutations[p][q] = Move();
        }
        partieVue = numPartie;
        std::memset(reducPile, 0, sizeof(reducPile));
        nulMinPly = 0;
        for (int p = 0; p < MAX_PLY; p++) { killers[p][0] = Move(); killers[p][1] = Move(); }
        for (int p = 0; p < MAX_TAMPON + 2; p++) { evalPile[p] = -INF_SCORE; doublesPile[p] = 0; }
    }
};
// État du fil principal (celui qui appelle searchBestMove) : les recherches sont sérialisées
// par les appelants, un seul suffit. Alloué une fois (environ 50 Ko et des tampons).
static EtatFil& etatPrincipal() { static EtatFil* e = new EtatFil(); return *e; }

uint64_t tbHits() { return etatPrincipal().tbHits; }

StatsTri statsTri() {
    const EtatFil& e = etatPrincipal();
    return {e.statCoupures, e.statPremier, e.statRangs, e.statCalmes, e.statCalmesPremier, e.statCalmesRangs};
}
uint64_t noeudsIteration(int profondeur) {
    return (profondeur >= 1 && profondeur <= MAX_PLY) ? etatPrincipal().noeudsIter[profondeur] : 0;
}
void remettreStatsTri() {
    EtatFil& e = etatPrincipal();
    e.statCoupures = e.statPremier = e.statRangs = 0;
    e.statCalmes = e.statCalmesPremier = e.statCalmesRangs = 0;
}

constexpr int CAP_MAX = 16384;
static inline void majCapHist(int16_t& v, int bonus) {
    v = (int16_t)std::clamp(v + bonus - v * std::abs(bonus) / CAP_MAX, -CAP_MAX, CAP_MAX);
}

// Correction de l'évaluation : empreintes de sous-ensembles de pièces (sans clé Zobrist dédiée : mélange des
// bitboards, quelques multiplications).
static inline int empreinteCorr(uint64_t a, uint64_t b2) {
    uint64_t k = a * 0x9E3779B97F4A7C15ull ^ (b2 + 0x632BE59BD9B4E019ull) * 0xBF58476D1CE4E5B9ull;
    k ^= k >> 29; k *= 0x94D049BB133111EBull; k ^= k >> 32;
    return (int)(k & (EtatFil::CORR_TAILLE - 1));
}
struct IndicesCorr { int pions, mineures, nonPions[COLOR_NB]; };
static inline IndicesCorr indicesCorr(const Board& b) {
    IndicesCorr r;
    r.pions = empreinteCorr(b.pieces[WHITE][PAWN], b.pieces[BLACK][PAWN]);
    r.mineures = empreinteCorr(b.pieces[WHITE][KNIGHT] | b.pieces[WHITE][BISHOP] | b.pieces[WHITE][KING],
                               b.pieces[BLACK][KNIGHT] | b.pieces[BLACK][BISHOP] | b.pieces[BLACK][KING]);
    for (int c = 0; c < COLOR_NB; c++)
        r.nonPions[c] = empreinteCorr(b.occupied[c] & ~b.pieces[c][PAWN], (uint64_t)c + 1);
    return r;
}
// Correction en centipions (point de vue du camp au trait).
static inline int correctionEval(const EtatFil& e, const Board& b, const IndicesCorr& ix) {
    const int us = b.sideToMove;
    // Poids : structure de pions 32, pièces mineures 24, autres pièces 24.
    // (Une correction par continuation des deux derniers coups, poids 24, a été essayée le
    // 18 décembre 2026 : −2,8 ± 5,4 Elo. Retirée.)
    const int v = 32 * e.corrPions[us][ix.pions] + 24 * e.corrMineures[us][ix.mineures]
                + 24 * (e.corrNonPions[WHITE][us][ix.nonPions[WHITE]] + e.corrNonPions[BLACK][us][ix.nonPions[BLACK]]);
    return v / 1024;
}
static inline void majCorr(int16_t& v, int bonus) {
    v = (int16_t)std::clamp(v + bonus - v * std::abs(bonus) / 1024, -1024, 1024);
}
static inline int corrigerEval(int ev, int corr) {
    return std::clamp(ev + corr, -MATE_SCORE + MAX_PLY + 1, MATE_SCORE - MAX_PLY - 1);
}

// Entrée de continuation j (0..3 ↔ coup joué 1, 2, 4, 6 demi-coups plus tôt).
static constexpr int STATS_RECUL[4] = {1, 2, 4, 6};
static inline int16_t* entreeStat(EtatFil& e, int j, Color c, const Move& m, int ply) {
    const int p = ply - STATS_RECUL[j];
    if (p < 0 || p >= MAX_TAMPON + 2) return nullptr;
    const Move& prec = e.pileCoups[p];
    if (prec.from < 0 || prec.piece == NO_PIECE) return nullptr;
    return &e.statCont[j][c][prec.piece][prec.to][m.piece][m.to];
}
// Cases attaquées par le camp `c` (historique principal séparé selon les cases menacées).
static Bitboard attaquesDe(const Board& b, Color c) {
    const Bitboard occ = b.allOccupied;
    Bitboard r = 0, bb;
    bb = b.pieces[c][PAWN];   while (bb) r |= PAWN_ATTACKS[c][popLSB(bb)];
    bb = b.pieces[c][KNIGHT]; while (bb) r |= KNIGHT_ATTACKS[popLSB(bb)];
    bb = b.pieces[c][BISHOP] | b.pieces[c][QUEEN]; while (bb) r |= bishopAttacks(popLSB(bb), occ);
    bb = b.pieces[c][ROOK] | b.pieces[c][QUEEN];   while (bb) r |= rookAttacks(popLSB(bb), occ);
    bb = b.pieces[c][KING];   while (bb) r |= KING_ATTACKS[popLSB(bb)];
    return r;
}
static std::chrono::steady_clock::time_point g_deadline;
// Limite de nœuds (« go nodes N » d'UCI, génération de données) : 0 = aucune. Comptée sur le fil
// principal ; les autres fils s'arrêtent avec lui.
static uint64_t g_limiteNoeuds = 0;
void definirLimiteNoeuds(uint64_t n) { g_limiteNoeuds = n; }
static std::atomic<bool> g_externalStop{false};
// Arrêt de la recherche en cours, partagé par tous ses fils.
static std::atomic<bool> g_stop{false};
static inline bool arret() { return g_stop.load(std::memory_order_relaxed); }

void requestStop() { g_externalStop = true; }

static const std::atomic<bool>* g_drapeauArret = nullptr;
void definirDrapeauArret(const std::atomic<bool>* drapeau) { g_drapeauArret = drapeau; }

// ============================================================================================
// Table de transposition, PARTAGÉE par tous les fils de recherche.
//
// Une entrée tient en deux mots de 64 bits lus et écrits sans verrou (atomiques « relâchés »,
// de simples accès mémoire sur x86 et ARM). Deux fils peuvent écrire la même entrée en même
// temps : on pourrait alors lire la clé de l'un et les données de l'autre. D'où l'astuce
// classique : on range clé XOR données, et une lecture n'est valide que si (mot 1 XOR mot 2)
// redonne la clé cherchée — une entrée déchirée échoue simplement à ce test.
//
// Données (64 bits) : score (32) | profondeur + 1 (8) | type de borne (2) | case de départ + 1
// (7, 0 = aucun coup) | case d'arrivée (6) | promotion (3). Seize octets par entrée au lieu de
// quarante-huit : trois fois plus de positions pour la même mémoire.
// ============================================================================================
struct EntreeTT {
    std::atomic<uint64_t> verif{0};
    std::atomic<uint64_t> donnees{0};
};
// Les entrées sont rangées par groupes de quatre, alignés sur une ligne de cache (64 octets).
// Une position peut aller dans l'une des quatre entrées de son groupe, et on écrase de préférence
// la moins utile (vide, ancienne ou peu profonde) au lieu de la dernière venue.
struct alignas(64) GroupeTT { EntreeTT e[4]; };
// Bloc aligné sur 2 Mo, en grandes pages sous Linux (memoire.h) ; mis à zéro : entrées vides
// (EntreeTT ne contient que des atomiques de 64 bits, dont la représentation nulle vaut 0).
struct LibererTT { void operator()(GroupeTT* p) const { memoire::libererGrand(p); } };
static std::unique_ptr<GroupeTT, LibererTT> g_ttGroupes;
static EntreeTT* g_tt = nullptr;
static uint64_t g_ttMask = 0;
static uint32_t g_ageTT = 0;     // âge des écritures (6 bits), avance à chaque recherche
constexpr int AGE_DECALAGE = 58;
constexpr uint64_t SANS_AGE = (1ULL << AGE_DECALAGE) - 1;

struct LectureTT { bool trouvee = false; int depth = -1; int score = 0; TTFlag flag = TT_EXACT; Move coup; };

static inline uint64_t emballerTT(int depth, int score, TTFlag flag, const Move& m) {
    const uint64_t de = m.from >= 0 ? (uint64_t)(m.from + 1) : 0;
    const uint64_t vers = m.to >= 0 ? (uint64_t)m.to : 0;
    return (uint64_t)(uint32_t)score | ((uint64_t)(uint8_t)(depth + 1) << 32) | ((uint64_t)flag << 40) |
           (de << 42) | (vers << 49) | ((uint64_t)(m.promotion & 7) << 55);
}
static inline bool lireEntree(EntreeTT& e, uint64_t cle, uint64_t& d) {
    const uint64_t v = e.verif.load(std::memory_order_relaxed);
    d = e.donnees.load(std::memory_order_relaxed);
    return (v ^ d) == cle && d != 0;
}
static inline LectureTT lireTT(uint64_t cle) {
    LectureTT r;
    uint64_t d = 0;
    EntreeTT* g = &g_tt[cle & g_ttMask & ~3ULL];
    int i = 0;
    while (i < 4 && !lireEntree(g[i], cle, d)) i++;
    if (i == 4) return r;
    d &= SANS_AGE;
    r.trouvee = true;
    r.score = (int)(int32_t)(uint32_t)(d & 0xFFFFFFFFu);
    r.depth = (int)((d >> 32) & 0xFF) - 1;
    r.flag = (TTFlag)((d >> 40) & 3);
    const int de = (int)((d >> 42) & 0x7F);
    if (de) {
        r.coup.from = de - 1;
        r.coup.to = (int)((d >> 49) & 0x3F);
        r.coup.promotion = (PieceType)((d >> 55) & 7);
    }
    return r;
}
// Prélecture : demande au processeur l'entrée de la position qu'on vient d'atteindre, pendant
// que la suite (légalité, échec, répétition…) se calcule ; la lecture de la table, souvent hors
// du cache, est alors presque gratuite.
static inline void prelireTT(uint64_t cle) {
#if defined(__GNUC__) || defined(__clang__)
    __builtin_prefetch(&g_tt[cle & g_ttMask]);
#else
    (void)cle;
#endif
}

static inline void ecrireEntree(EntreeTT& e, uint64_t cle, uint64_t d) {
    e.verif.store(cle ^ d, std::memory_order_relaxed);
    e.donnees.store(d, std::memory_order_relaxed);
}
static inline void ecrireTT(uint64_t cle, int depth, int score, TTFlag flag, const Move& m) {
    EntreeTT* g = &g_tt[cle & g_ttMask & ~3ULL];
    const uint64_t age = (uint64_t)(g_ageTT & 63) << AGE_DECALAGE;
    // 1. La même position est déjà là : on la met à jour, sauf si l'ancienne note est nettement
    //    plus profonde et de cette recherche (une note exacte remplace toujours). On garde son
    //    coup si la nouvelle écriture n'en a pas.
    for (int i = 0; i < 4; i++) {
        uint64_t ancien;
        if (!lireEntree(g[i], cle, ancien)) continue;
        const int profAncienne = (int)((ancien >> 32) & 0xFF) - 1;
        const bool memeAge = (ancien >> AGE_DECALAGE) == (g_ageTT & 63);
        if (flag != TT_EXACT && memeAge && depth + 3 < profAncienne) return;
        Move coup = m;
        if (coup.from < 0 && ((ancien >> 42) & 0x7F)) {
            coup.from = (int)((ancien >> 42) & 0x7F) - 1;
            coup.to = (int)((ancien >> 49) & 0x3F);
            coup.promotion = (PieceType)((ancien >> 55) & 7);
        }
        ecrireEntree(g[i], cle, emballerTT(depth, score, flag, coup) | age);
        return;
    }
    // 2. Sinon on remplace l'entrée la moins précieuse : vide, sinon la plus ancienne et la moins
    //    profonde (8 niveaux de profondeur par recherche d'écart d'âge).
    int victime = 0, pire = INT32_MAX;
    for (int i = 0; i < 4; i++) {
        const uint64_t d = g[i].donnees.load(std::memory_order_relaxed);
        if (d == 0) { victime = i; break; }
        const int prof = (int)((d >> 32) & 0xFF) - 1;
        const int ecartAge = (int)((g_ageTT - (uint32_t)(d >> AGE_DECALAGE)) & 63);
        const int valeur = prof - 8 * ecartAge;
        if (valeur < pire) { pire = valeur; victime = i; }
    }
    ecrireEntree(g[victime], cle, emballerTT(depth, score, flag, m) | age);
}

// Nulle par repetition, vue depuis la recherche. La position courante est le dernier element
// de e.chemin.
//  - On ne remonte que jusqu'au dernier coup irreversible (prise ou coup de pion) : au-dela,
//    aucune repetition n'est possible. L'ancienne version relisait TOUTE la partie a chaque
//    noeud.
//  - Une position deja rencontree DANS le chemin explore est traitee comme nulle des la
//    premiere repetition : si un camp peut y revenir une fois, il peut y revenir encore. Cela
//    evite de chercher trois fois la meme boucle avant de la reconnaitre.
//  - Une position de la partie reelle doit, elle, avoir ete vue deux fois (regle des trois
//    occurrences) : une seule ne suffit pas a declarer la nulle.
static bool isRepetitionDraw(const EtatFil& e, const Board& b) {
    const size_t n = e.chemin.size();
    if (n < 3) return false;
    const size_t fin = n - 1;
    const size_t limite = (size_t)b.halfmoveClock < fin ? fin - (size_t)b.halfmoveClock : 0;
    int vues = 0;
    for (size_t i = fin; i-- > limite; ) {
        if (e.chemin[i] != b.hashKey) continue;
        if (i >= e.indiceRacine) return true;
        if (++vues >= 2) return true;
    }
    return false;
}

bool debugIsRepetitionDraw(const Board& b, const std::vector<uint64_t>& history) {
    int count = 0;
    for (uint64_t h : history) if (h == b.hashKey) count++;
    return count >= 3;
}

void initTranspositionTable(size_t sizeMB) {
    g_generationTT++;
    size_t bytes = sizeMB * 1024 * 1024;
    size_t numEntries = bytes / sizeof(EntreeTT);
    // Arrondir a la puissance de 2 inferieure pour indexer par masque de bits (rapide).
    // Minimum de 1024 entrees : avec une taille tres faible, pow2 pourrait tomber a 1 et
    // g_ttMask a 0, rendant la table inutilisable (toutes les positions au meme emplacement).
    size_t pow2 = 1024;
    while (pow2 * 2 <= numEntries) pow2 *= 2;
    g_ttGroupes.reset();
    // Mémoire insuffisante (grande table demandée) : moitié moins, jusqu'à ce que ça tienne
    GroupeTT* p = nullptr;
    while (!(p = static_cast<GroupeTT*>(memoire::allouerGrand(pow2 / 4 * sizeof(GroupeTT)))) && pow2 > 1024) pow2 /= 2;
    if (!p) { std::fprintf(stderr, "table de transposition : mémoire insuffisante\n"); std::abort(); }
    g_ttGroupes.reset(p);
    g_tt = &g_ttGroupes.get()->e[0];
    g_ttMask = pow2 - 1;
}


// Scores de mat dans la table de transposition. Un mat se mesure depuis la RACINE
// (MATE_SCORE - ply) ; or une même position peut être retrouvée à une autre distance de la
// racine, et à la recherche suivante la racine a avancé. On stocke donc la distance au mat
// depuis la position elle-même, et on la reconvertit à la lecture. Sans cela, un « mat en 7 »
// mémorisé restait « mat en 7 » coup après coup : le moteur ne progressait plus vers le mat et
// pouvait répéter la position (roi + dame contre roi annulé par répétition).
static inline int scoreVersTT(int score, int ply) {
    if (score > MATE_SCORE - 1000) return score + ply;
    if (score < -MATE_SCORE + 1000) return score - ply;
    return score;
}
static inline int scoreDepuisTT(int score, int ply) {
    if (score > MATE_SCORE - 1000) return score - ply;
    if (score < -MATE_SCORE + 1000) return score + ply;
    return score;
}

static bool timeUp(const EtatFil& e) {
    if (arret()) return true;
    if (g_limiteNoeuds && e.noeuds >= g_limiteNoeuds && &e == &etatPrincipal()) {
        g_stop.store(true, std::memory_order_relaxed);
        return true;
    }
    if (g_externalStop.load(std::memory_order_relaxed) ||
        (g_drapeauArret && g_drapeauArret->load(std::memory_order_relaxed))) {
        g_stop.store(true, std::memory_order_relaxed);
        return true;
    }
    if ((e.noeuds & 1023) == 0) {
        const_cast<EtatFil&>(e).noeudsPublies.store(e.noeuds, std::memory_order_relaxed);
        const auto maintenant = std::chrono::steady_clock::now();
        if (maintenant > g_deadline) {
            g_stop.store(true, std::memory_order_relaxed);
            return true;
        }
    }
    return false;
}

static bool sameMove(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.promotion == b.promotion;
}

static bool hasNonPawnMaterial(const Board& b, Color c) {
    return (b.pieces[c][KNIGHT] | b.pieces[c][BISHOP] | b.pieces[c][ROOK] | b.pieces[c][QUEEN]) != 0;
}

// Note de tri d'un coup À LA RACINE (la recherche elle-même trie par étapes, voir recherche.inc) :
// coup de la profondeur précédente, prises gagnantes (MVV-LVA + historique des prises), promotions,
// prises perdantes, puis les coups calmes dans l'ordre de génération.
static int noteRacine(const EtatFil& e, const Board& b, const Move& m, const Move& ttMove) {
    if (ttMove.from != -1 && sameMove(m, ttMove)) return 1000000;
    if (m.captured != NO_PIECE) {
        const int mvvLva = PIECE_VALUE[m.captured] * 10 - PIECE_VALUE[m.piece] + e.capHist[m.piece][m.to][m.captured] / 15;
        return (b.see(m) >= 0 ? 100000 : 20000) + mvvLva;
    }
    if (m.promotion != NO_PIECE) return 90000 + PIECE_VALUE[m.promotion];
    return 0;
}

// Tri par insertion, STABLE, du meilleur au moins bon : même ordre que std::stable_sort, mais
// sans allouer de tampon temporaire à chaque nœud (stable_sort en demande un à chaque appel) ;
// pour quelques dizaines de coups déjà en partie ordonnés, c'est aussi le plus rapide.
static void trierStable(std::vector<std::pair<int, Move>>& v, size_t debut = 0) {
    for (size_t i = debut + 1; i < v.size(); i++) {
        if (v[i].first <= v[i - 1].first) continue;
        const std::pair<int, Move> x = v[i];
        size_t j = i;
        while (j > debut && v[j - 1].first < x.first) { v[j] = v[j - 1]; j--; }
        v[j] = x;
    }
}

// Tri paresseux pour la recherche : la plupart des coupures arrivent dès les premiers coups, le
// reste de la liste n'a alors jamais besoin d'être trié. Les PREMIERS coups sont choisis un à un
// (le meilleur restant, le premier en cas d'égalité, puis décalage du reste : l'ordre des autres
// est conservé) ; au-delà, le reste est trié d'un coup. Ordre final identique à trierStable.
constexpr size_t COUPS_CHOISIS = 3;
static Move prendreCoup(std::vector<std::pair<int, Move>>& v, size_t i) {
    if (i < COUPS_CHOISIS) {
        size_t m = i;
        for (size_t j = i + 1; j < v.size(); j++)
            if (v[j].first > v[m].first) m = j;
        if (m != i) std::rotate(v.begin() + i, v.begin() + m, v.begin() + m + 1);
    } else if (i == COUPS_CHOISIS) {
        trierStable(v, i);
    }
    return v[i].second;
}

// Trie les coups de la racine du meilleur au moins bon. Tri STABLE : à note égale, l'ordre de
// génération est conservé, donc la recherche est reproductible quel que soit le compilateur.
static void trierRacine(EtatFil& e, const Board& b, std::vector<Move>& moves, const Move& ttMove) {
    std::vector<std::pair<int, Move>>& notes = e.tri[0];
    notes.clear();
    for (const Move& m : moves) notes.emplace_back(noteRacine(e, b, m, ttMove), m);
    trierStable(notes);
    for (size_t i = 0; i < moves.size(); i++) moves[i] = notes[i].second;
}

// --------------------------------------------------------------------------------------------
// Répétition évitable au coup suivant (algorithme « cuckoo », Marcel van Kervinck 2013, repris
// par Stockfish). Une table de hachage à coucou contient, pour chaque coup réversible possible
// (cavalier, fou, tour, dame, roi, des deux camps, entre deux cases), la différence de clé
// Zobrist qu'il produit. Si la différence entre la position courante et une position antérieure
// (même camp au trait adverse, au plus halfmoveClock demi-coups) est un tel coup et que le
// chemin est libre, le camp au trait PEUT y revenir : la position vaut au moins nulle.
// --------------------------------------------------------------------------------------------
namespace {
constexpr int TAILLE_COUCOU = 8192;
uint64_t g_cleCoucou[TAILLE_COUCOU];
uint8_t g_coupCoucou[TAILLE_COUCOU][2];   // cases de départ et d'arrivée
Bitboard g_entre[SQ_NB][SQ_NB];           // cases strictement entre deux cases alignées
inline int h1Coucou(uint64_t h) { return (int)(h & 0x1FFF); }
inline int h2Coucou(uint64_t h) { return (int)((h >> 16) & 0x1FFF); }

void initCoucou() {
    for (int a = 0; a < SQ_NB; a++)
        for (int c = 0; c < SQ_NB; c++) {
            g_entre[a][c] = 0;
            if (a == c) continue;
            if (rookAttacks(a, 0) & sqBB(c)) g_entre[a][c] = rookAttacks(a, sqBB(c)) & rookAttacks(c, sqBB(a));
            else if (bishopAttacks(a, 0) & sqBB(c)) g_entre[a][c] = bishopAttacks(a, sqBB(c)) & bishopAttacks(c, sqBB(a));
        }
    std::memset(g_cleCoucou, 0, sizeof(g_cleCoucou));
    std::memset(g_coupCoucou, 0, sizeof(g_coupCoucou));
    int nombre = 0;
    for (int col = 0; col < COLOR_NB; col++)
        for (int pt = KNIGHT; pt <= KING; pt++)
            for (int s1 = 0; s1 < SQ_NB; s1++)
                for (int s2 = s1 + 1; s2 < SQ_NB; s2++) {
                    Bitboard att = pt == KNIGHT ? KNIGHT_ATTACKS[s1] : pt == BISHOP ? bishopAttacks(s1, 0)
                                 : pt == ROOK ? rookAttacks(s1, 0) : pt == QUEEN ? queenAttacks(s1, 0) : KING_ATTACKS[s1];
                    if (!(att & sqBB(s2))) continue;
                    uint64_t cle = ZOBRIST_PIECE[col][pt][s1] ^ ZOBRIST_PIECE[col][pt][s2] ^ ZOBRIST_SIDE;
                    uint8_t coup[2] = {(uint8_t)s1, (uint8_t)s2};
                    int i = h1Coucou(cle);
                    for (;;) {
                        std::swap(g_cleCoucou[i], cle);
                        std::swap(g_coupCoucou[i][0], coup[0]);
                        std::swap(g_coupCoucou[i][1], coup[1]);
                        if (cle == 0) break;   // case vide atteinte
                        i = i == h1Coucou(cle) ? h2Coucou(cle) : h1Coucou(cle);
                    }
                    nombre++;
                }
    (void)nombre;   // 3668 coups
}
// Une seule fois (initialisation statique, sûre entre fils), après les tables d'attaques.
void assurerCoucou() { static const bool fait = (initCoucou(), true); (void)fait; }
} // namespace

// Vrai si le camp au trait peut, par un coup réversible, revenir à une position du chemin
// (ou de la partie, si elle s'y est déjà répétée). La position courante est e.chemin.back().
static bool repetitionEvitable(const EtatFil& e, const Board& b, int ply) {
    const int n = (int)e.chemin.size();
    int fin = std::min(b.halfmoveClock, n - 1);
    // Pas au-delà d'un coup nul de la branche : la suite des clés n'y est plus une suite de coups.
    for (int t = 1; t <= fin && t <= ply; t++)
        if (e.pileCoups[ply - t].from < 0) { fin = t - 1; break; }
    if (fin < 3) return false;
    const uint64_t* k = e.chemin.data() + (n - 1);   // k[-t] = clé t demi-coups plus tôt
    const uint64_t cle0 = k[0];
    uint64_t autre = cle0 ^ k[-1] ^ ZOBRIST_SIDE;
    for (int i = 3; i <= fin; i += 2) {
        autre ^= k[-(i - 1)] ^ k[-i] ^ ZOBRIST_SIDE;
        if (autre != 0) continue;
        const uint64_t cleCoup = cle0 ^ k[-i];
        int j = h1Coucou(cleCoup);
        if (g_cleCoucou[j] != cleCoup) { j = h2Coucou(cleCoup); if (g_cleCoucou[j] != cleCoup) continue; }
        const int s1 = g_coupCoucou[j][0], s2 = g_coupCoucou[j][1];
        if (g_entre[s1][s2] & b.allOccupied) continue;
        const int depart = b.pieceOn[s1] != NO_PIECE ? s1 : s2;
        if (b.pieceOn[depart] == NO_PIECE || b.colorOn[depart] != b.sideToMove) continue;
        const int indice = n - 1 - i;
        if (indice >= (int)e.indiceRacine) return true;      // dans la branche explorée
        // Avant la racine : la position doit s'y être déjà répétée (comme isRepetitionDraw).
        const int limite = std::max(0, n - 1 - b.halfmoveClock);
        for (int t = indice - 1; t >= limite; t--)
            if (e.chemin[t] == k[-i]) return true;
    }
    return false;
}

// La position courante a-t-elle déjà été rencontrée (partie ou branche, depuis le dernier coup
// irréversible) ? Sert à TTPrudence : une note de table peut alors ignorer la répétition.
static bool dejaVue(const EtatFil& e, const Board& b) {
    const int n = (int)e.chemin.size();
    const int limite = std::max(0, n - 1 - b.halfmoveClock);
    for (int t = n - 3; t >= limite; t -= 2)
        if (e.chemin[t] == b.hashKey) return true;
    return false;
}

#include "recherche.inc"

namespace {
struct SuiviNnue {
    Board& b;
    SuiviNnue(Board& plateau, EtatFil& e) : b(plateau) { nnue::suivrePlateau(b, e.pileNnue); }
    ~SuiviNnue() { nnue::arreterSuivi(b); }
};
}

// ============================================================================================
// Multicœur : « Lazy SMP ». Des fils auxiliaires cherchent la MÊME position que le fil principal,
// chacun de son côté, sans se coordonner : ils partagent seulement la table de transposition.
// Ce qu'un fil a analysé, les autres le retrouvent dans la table au lieu de le recalculer ; et
// comme ils ne vont pas au même rythme (profondeurs décalées, ordres de coups qui divergent),
// ils explorent des branches différentes et s'alimentent mutuellement. Le fil principal décide
// seul du coup joué ; les auxiliaires s'arrêtent dès qu'il a fini.
// C'est la méthode de presque tous les moteurs actuels : simple, robuste, et le gain dépasse
// celui de schémas de partage du travail bien plus compliqués.
// ============================================================================================
static int g_nombreFils = 1;
void definirNombreFils(int n) { g_nombreFils = std::max(1, std::min(n, 64)); }
int nombreFils() { return g_nombreFils; }

#ifndef __EMSCRIPTEN__
static std::vector<std::unique_ptr<EtatFil>> g_etatsAux;   // gardés d'une recherche à l'autre

static void filAuxiliaire(EtatFil& e, Board b, int maxDepth, int numero) {
    SuiviNnue suivi(b, e);
    std::vector<Move> rootMoves;
    generateLegalMoves(b, rootMoves);
    if (rootMoves.empty()) return;
    Move meilleur;
    // Un fil sur deux commence une profondeur plus loin : les fils ne marchent pas en rang serré.
    for (int depth = 1 + (numero & 1); depth <= maxDepth && !arret(); depth++) {
        e.profRacine = depth;
        trierRacine(e, b, rootMoves, meilleur);
        int alpha = -INF_SCORE;
        const int beta = INF_SCORE;
        int best = -INF_SCORE;
        Move meilleurIci = rootMoves[0];
        for (auto& m : rootMoves) {
            Undo u;
            b.makeMove(m, u);
            e.chemin.push_back(b.hashKey);
            int score;
            if (&m == &rootMoves[0]) {
                score = -negamax(e, b, depth - 1, -beta, -alpha, 1, m);
            } else {
                score = -negamax(e, b, depth - 1, -alpha - 1, -alpha, 1, m, Move(), true);
                if (score > alpha && !arret()) score = -negamax(e, b, depth - 1, -beta, -alpha, 1, m);
            }
            e.chemin.pop_back();
            b.unmakeMove(m, u);
            if (arret()) return;
            if (score > best) { best = score; meilleurIci = m; }
            if (best > alpha) alpha = best;
        }
        meilleur = meilleurIci;
    }
}

// Lance les fils auxiliaires et, à sa destruction, les arrête et les attend : quel que soit le
// chemin de sortie de searchBestMove (temps écoulé, mat trouvé, profondeur maximale).
struct GroupeFils {
    std::vector<std::thread> fils;
    GroupeFils(const Board& b, const std::vector<uint64_t>& partie, int maxDepth) {
        const int n = g_nombreFils - 1;
        while ((int)g_etatsAux.size() < n) g_etatsAux.emplace_back(new EtatFil());
        for (int i = 0; i < n; i++) {
            EtatFil& e = *g_etatsAux[i];
            e.preparer(b, partie);
            fils.emplace_back(filAuxiliaire, std::ref(e), b, maxDepth, i + 1);
        }
    }
    ~GroupeFils() {
        g_stop.store(true, std::memory_order_relaxed);
        for (auto& f : fils) f.join();
    }
    uint64_t noeuds() const {
        uint64_t n = 0;
        for (size_t i = 0; i < fils.size(); i++) n += g_etatsAux[i]->noeudsPublies.load(std::memory_order_relaxed);
        return n;
    }
};
#endif


SearchResult searchBestMove(Board& b, int maxDepth, int timeLimitMs,
                            const std::vector<uint64_t>& gameHistory,
                            const RapporteurRecherche& rapporteur,
                            int tempsSoupleMs) {
    if (!g_tt) initTranspositionTable(64);
    g_ageTT++;   // les entrées des recherches précédentes vieillissent
    if (!g_lmrPret) initLmr();
    assurerCoucou();
    EtatFil& e = etatPrincipal();
    e.preparer(b, gameHistory);
    SuiviNnue suiviNnue(b, e);
    g_externalStop = false;
    g_stop = false;
    const auto debutRecherche = std::chrono::steady_clock::now();
    g_deadline = debutRecherche + std::chrono::milliseconds(timeLimitMs);

    SearchResult result;
    std::vector<Move> rootMoves;
    generateLegalMoves(b, rootMoves);
    if (rootMoves.empty()) return result;
    // Position dans les tables de finales : seulement les coups qui gardent le meilleur résultat
    // (et progressent vers lui) ; la recherche choisit parmi eux.
    {
        int wdl;
        if (syzygy::piecesMax() > 0 && popCount(b.allOccupied) <= std::min(syzygy::piecesMax(), g_m.tbLimite))
            syzygy::filtrerRacine(b, rootMoves, wdl);
    }
    result.bestMove = rootMoves[0];
    e.tbHits = 0;

#ifndef __EMSCRIPTEN__
    std::unique_ptr<GroupeFils> groupe;
    if (g_nombreFils > 1) groupe.reset(new GroupeFils(b, gameHistory, maxDepth));
    auto noeudsTotaux = [&]() { return e.noeuds + (groupe ? groupe->noeuds() : 0); };
#else
    auto noeudsTotaux = [&]() { return e.noeuds; };
#endif

    int prevScore = 0;
    int stabilite = 0;           // profondeurs consécutives avec le même meilleur coup
    Move coupPrecedent;
    for (int depth = 1; depth <= maxDepth; depth++) {
        e.profRacine = depth;
        // Aspiration windows : a partir d'une certaine profondeur, on parie que le score restera
        // proche de celui de la profondeur precedente et on cherche dans une fenetre etroite
        // (bien plus rapide). Largeur reglee a 50 : a 25 la fenetre echouait dans 25 recherches
        // sur 42, contre 9 a 50 -- et une fenetre de 100 ne provoque plus aucun echec mais
        // devient trop large pour accelerer quoi que ce soit (6.24M noeuds contre 5.50M).
        int windowSize = g_m.aspiration;
        int alpha, beta;
        bool prevIsMateScore = (prevScore > MATE_SCORE - 1000) || (prevScore < -MATE_SCORE + 1000);
        if (depth >= 4 && !prevIsMateScore) { alpha = prevScore - windowSize; beta = prevScore + windowSize; }
        else { alpha = -INF_SCORE; beta = INF_SCORE; }

        int best;
        Move bestMoveThisDepth;
        std::vector<Move> variante;   // variante principale de la dernière passe
        bool completedDepth;
        // Nœuds du fil principal consacrés au meilleur coup / à toute la racine, dans la dernière
        // passe de cette profondeur (gestion du temps par les nœuds).
        uint64_t noeudsMeilleur = 0, noeudsRacine = 0;

        while (true) {
            // Le meilleur coup de la profondeur precedente passe en tete : il sera cherche en
            // fenetre complete, les autres devront seulement prouver qu'ils ne font pas mieux.
            trierRacine(e, b, rootMoves, depth > 1 ? result.bestMove : Move());
            best = -INF_SCORE;
            bestMoveThisDepth = rootMoves[0];
            variante.clear();
            completedDepth = true;
            int searchAlpha = alpha;
            noeudsMeilleur = noeudsRacine = 0;
            uint64_t noeudsDuMeilleur = 0;

            for (auto& m : rootMoves) {
                const uint64_t noeudsAvant = e.noeuds;
                Undo u;
                b.makeMove(m, u);
                e.chemin.push_back(b.hashKey);
                // PVS a la racine : premier coup en fenetre complete, les autres en fenetre
                // nulle, recherches a nouveau seulement s'ils font mieux.
                int score;
                if (&m == &rootMoves[0]) {
                    score = -negamax(e, b, depth - 1, -beta, -searchAlpha, 1, m);
                } else {
                    score = -negamax(e, b, depth - 1, -searchAlpha - 1, -searchAlpha, 1, m, Move(), true);
                    if (score > searchAlpha && score < beta && !arret())
                        score = -negamax(e, b, depth - 1, -beta, -searchAlpha, 1, m);
                }
                e.chemin.pop_back();
                b.unmakeMove(m, u);
                if (arret()) { completedDepth = false; break; }
                const uint64_t noeudsCoup = e.noeuds - noeudsAvant;
                noeudsRacine += noeudsCoup;
                if (score > best) {
                    best = score; bestMoveThisDepth = m; noeudsDuMeilleur = noeudsCoup;
                    // Variante : ce coup puis celle de l'enfant (cherché en fenêtre complète dès
                    // qu'il bat searchAlpha ; le premier coup l'est toujours).
                    variante.assign(1, m);
                    if (&m == &rootMoves[0] || score > searchAlpha)
                        variante.insert(variante.end(), e.pvTab[1], e.pvTab[1] + e.pvLen[1]);
                }
                if (best > searchAlpha) searchAlpha = best;
            }
            noeudsMeilleur = noeudsDuMeilleur;

            if (!completedDepth) break;

            // Le score est sorti de la fenetre. Plutot que de repartir aussitot en fenetre
            // complete, on ELARGIT progressivement du cote qui a echoue : si on a rate la cible
            // de peu, une fenetre doublee suffit souvent, et elle reste bien plus rapide qu'une
            // recherche sans bornes.
            //
            // Un score de MAT fait exception : sa valeur est enorme et discontinue (un mat en 4
            // et un mat en 5 different de milliers de points). Elargir par doublement prendrait
            // trop d'iterations ; on passe directement en fenetre complete.
            // Le score est sorti de la fenetre : on relance cette profondeur SANS bornes.
            // L'elargissement progressif (doubler la fenetre) a ete teste et s'est revele plus
            // couteux : chaque elargissement relance toute la profondeur, alors que la table de
            // transposition rend la recherche complete bien moins chere qu'une premiere fois.
            // Mesure sur 6 positions : elargissement 5.77M noeuds contre 5.50M en direct.
            if (best <= alpha || best >= beta) {
                // Option AspCroissance : élargir du côté qui a échoué (fenêtre × facteur), sauf
                // pour un score de mat ou une fenêtre devenue trop large.
                const bool mat = std::abs(best) >= MATE_SCORE - MAX_PLY;
                if (g_m.aspCroissance > 0 && !mat && windowSize < 2000) {
                    windowSize = windowSize * g_m.aspCroissance / 100 + 1;
                    if (best <= alpha) { beta = (alpha + beta) / 2; alpha = std::max(-INF_SCORE, best - windowSize); }
                    else               { beta = std::min(INF_SCORE, best + windowSize); }
                } else {
                    alpha = -INF_SCORE; beta = INF_SCORE;
                }
                continue;
            }
            break; // score dans la fenetre : resultat fiable
        }

        if (!completedDepth) {
            // Profondeur interrompue (temps ou nœuds épuisés). Si un coup a déjà battu, À CETTE
            // profondeur, le meilleur coup de la précédente (cherché en premier et terminé), il
            // est plus sûr que lui : on le joue. Un coup interrompu ne compte pas, son score
            // n'est pas fiable.
            if (depth > 1 && best > -INF_SCORE && !sameMove(bestMoveThisDepth, result.bestMove)) {
                result.bestMove = bestMoveThisDepth;
                if (best > alpha && best < beta) result.score = best;
            }
            break;
        }
        const int scorePrecedent = prevScore;
        stabilite = (depth > 1 && sameMove(bestMoveThisDepth, coupPrecedent)) ? stabilite + 1 : 0;
        coupPrecedent = bestMoveThisDepth;
        result.bestMove = bestMoveThisDepth;
        result.score = best;
        result.depthReached = depth;
        e.noeudsIter[depth] = e.noeuds;
        prevScore = best;

        if (rapporteur) {
            InfoRecherche info;
            info.profondeur   = depth;
            info.noeuds       = noeudsTotaux();
            info.tempsMs      = (int)std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::steady_clock::now() - debutRecherche).count();
            info.meilleurCoup = bestMoveThisDepth;
            info.variante     = variante;
            // La distance au mat est connue ICI, ou MATE_SCORE a un sens. L'appelant n'a pas a
            // refaire ce calcul et ne pourrait pas le faire sans dupliquer la convention de
            // score du moteur.
            if (best > MATE_SCORE - MAX_PLY) {
                info.estMat = true;
                // MATE_SCORE - best est une distance en DEMI-coups ; UCI compte en coups et
                // arrondit vers le haut, « mate 1 » designant un mat au demi-coup suivant.
                info.matEnCoups = (MATE_SCORE - best + 1) / 2;
            } else if (best < -MATE_SCORE + MAX_PLY) {
                info.estMat = true;
                info.matEnCoups = -((MATE_SCORE + best + 1) / 2);
            } else {
                info.scoreCp = best;
            }
            rapporteur(info);
        }

        auto it = std::find_if(rootMoves.begin(), rootMoves.end(),
            [&](const Move& m) { return sameMove(m, bestMoveThisDepth); });
        if (it != rootMoves.begin() && it != rootMoves.end()) std::iter_swap(rootMoves.begin(), it);

        // Mat trouvé : inutile de chercher plus profond, mais SEULEMENT si cette profondeur
        // couvre la distance du mat. Un score de mat peut remonter de la table de transposition
        // dès la profondeur 1 (position déjà vue) : s'arrêter là jouait le coup mémorisé, pas
        // forcément le plus court, et le moteur pouvait tourner autour du mat sans le donner.
        if (best > MATE_SCORE - MAX_PLY && MATE_SCORE - best <= depth) break;
        if (best < -MATE_SCORE + MAX_PLY && MATE_SCORE + best <= depth) break;

        // Limite souple : faut-il entamer la profondeur suivante ?
        if (tempsSoupleMs > 0 && depth >= 6) {
            // Meilleur coup stable depuis plusieurs profondeurs : la suite changera rarement
            // d'avis, on s'arrête plus tôt. Coup qui vient de changer : on prolonge.
            const int STABILITE[] = {g_m.tempsStab0, g_m.tempsStab1, g_m.tempsStab2, g_m.tempsStab3, g_m.tempsStab4};
            double facteur = STABILITE[std::min(stabilite, 4)] / 100.0;
            // Part des nœuds consacrée au meilleur coup : 90 % = choix évident, on peut jouer
            // plus tôt ; 30 % = plusieurs coups se disputent la première place, on réfléchit
            // plus longtemps.
            if (noeudsRacine > 0) {
                const double part = (double)noeudsMeilleur / (double)noeudsRacine;
                facteur *= std::clamp((g_m.tempsPartBase / 100.0 - part) * g_m.tempsPartPente / 100.0, 0.5, 2.0);
            }
            // Score en baisse depuis la profondeur précédente : la position cache un problème,
            // on prolonge (jusqu'à × 1,6) ; en hausse : un peu moins de temps.
            const bool mat = std::abs(best) > MATE_SCORE - 1000 || std::abs(scorePrecedent) > MATE_SCORE - 1000;
            if (!mat) facteur *= std::clamp(1.0 + (scorePrecedent - best) / (double)g_m.tempsScoreDiv,
                                            g_m.tempsScoreMin / 100.0, g_m.tempsScoreMax / 100.0);
            const double ecoule = (double)std::chrono::duration_cast<std::chrono::milliseconds>(
                                      std::chrono::steady_clock::now() - debutRecherche).count();
            // La profondeur suivante coûtera environ deux fois la précédente : ne pas l'entamer
            // si elle a peu de chances de finir avant la limite (sinon le temps de toute la
            // profondeur interrompue serait perdu).
            // (Arrêter AU COURS d'une profondeur, à une limite souple : −16 et −6 Elo, retiré.)
            if (ecoule >= tempsSoupleMs * facteur * g_m.tempsProchaine / 100.0) break;
        }
    }
#ifndef __EMSCRIPTEN__
    if (groupe) {
        groupe.reset();                          // arrête et attend les fils auxiliaires
        uint64_t n = e.noeuds;
        for (int i = 0; i < g_nombreFils - 1; i++) n += g_etatsAux[i]->noeuds;
        result.nodes = n;
        return result;
    }
#endif
    result.nodes = e.noeuds;
    return result;
}

std::vector<ScoredMove> searchAllRootMoves(Board& b, int maxDepth, int timeLimitMs,
                                           const std::vector<uint64_t>& gameHistory,
                                           int* depthReached, uint64_t* nodes) {
    if (!g_tt) initTranspositionTable(64);
    g_ageTT++;   // les entrées des recherches précédentes vieillissent
    if (!g_lmrPret) initLmr();
    assurerCoucou();
    EtatFil& e = etatPrincipal();
    e.preparer(b, gameHistory);
    SuiviNnue suiviNnue(b, e);
    g_externalStop = false;
    g_stop = false;
    g_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeLimitMs);

    std::vector<Move> rootMoves;
    generateLegalMoves(b, rootMoves);
    std::vector<ScoredMove> result;
    if (rootMoves.empty()) return result;

    for (const Move& m : rootMoves) result.push_back({m, -INF_SCORE});

    // Approfondissement progressif : on garde le dernier classement complet obtenu.
    std::vector<ScoredMove> lastComplete;
    int completedDepth = 0;
    for (int depth = 1; depth <= maxDepth; depth++) {
        bool completed = true;
        for (auto& sm : result) {
            Undo u;
            b.makeMove(sm.move, u);
            e.chemin.push_back(b.hashKey);
            // Fenetre COMPLETE : indispensable pour obtenir un score exact et non une borne.
            sm.score = -negamax(e, b, depth - 1, -INF_SCORE, INF_SCORE, 1, sm.move);
            e.chemin.pop_back();
            b.unmakeMove(sm.move, u);
            if (arret()) { completed = false; break; }
        }
        if (!completed) break;
        completedDepth = depth;
        lastComplete = result;
        // Trier ameliore aussi l'elagage a la profondeur suivante
        std::sort(lastComplete.begin(), lastComplete.end(),
                  [](const ScoredMove& x, const ScoredMove& y) { return x.score > y.score; });
        result = lastComplete;
    }

    if (lastComplete.empty()) {   // temps epuise avant la premiere profondeur complete
        lastComplete = result;
        std::sort(lastComplete.begin(), lastComplete.end(),
                  [](const ScoredMove& x, const ScoredMove& y) { return x.score > y.score; });
    }
    if (depthReached) *depthReached = completedDepth;
    if (nodes) *nodes = e.noeuds;
    return lastComplete;
}
