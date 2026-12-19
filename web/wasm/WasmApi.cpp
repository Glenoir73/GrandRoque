// SPDX-License-Identifier: GPL-3.0-or-later
// WasmApi.cpp — Interface C du moteur d'échecs pour WebAssembly (Emscripten).
//
// Réutilise tel quel le moteur des versions Windows, Linux et Android (core/engine) et le
// réglage des niveaux (core/game : choisirCoupMoteur). Ce fichier n'expose qu'une API simple
// appelée par chess_worker.js, qui fait tourner le moteur dans un Web Worker : la page ne se
// fige jamais pendant que l'IA réfléchit ou que l'analyse tourne.
//
// Un seul fil (pas de SharedArrayBuffer) : aucun en-tête COOP/COEP n'est nécessaire.
//
// Conventions :
//   - positions au format FEN, une par ligne, la dernière étant la position courante (les
//     précédentes servent à détecter les répétitions) ;
//   - scores en centipions, du point de vue du camp AU TRAIT ;
//   - coups en notation UCI (« e2e4 », « e7e8q »).
#include "../../core/engine/nnue.h"
#include "../../core/engine/board.h"
#include "../../core/engine/eval.h"
#include "../../core/engine/search.h"
#include "../../core/game/game.h"

#include <cstdint>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
// Progression de l'analyse : envoyée à la page à chaque profondeur terminée.
EM_JS(void, echecs_report_info, (int request, int depth, int score, int mate, const char* move, double nodes, double timeMs), {
    if (typeof self !== 'undefined' && self.postMessage)
        self.postMessage({ type: 'info', id: request, depth: depth, score: score, mate: mate,
                           text: UTF8ToString(move), nodes: nodes, timeMs: timeMs });
});
#else
#define EMSCRIPTEN_KEEPALIVE
static void echecs_report_info(int, int, int, int, const char*, double, double) {}
#endif

namespace {

std::string g_out;                 // dernier résultat JSON (valide jusqu'à l'appel suivant)
bool        g_analysedSinceAi = false;
bool        g_ready = false;

bool parsePositions(const char* text, std::vector<uint64_t>& hashes, Board& current) {
    std::istringstream in(text ? text : "");
    std::string line;
    bool any = false;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        Board b;
        if (!b.loadFEN(line)) return false;
        hashes.push_back(b.hashKey);
        current = b;
        any = true;
    }
    return any;
}

// Score « mat en N » : N > 0 si le camp au trait mate, N < 0 s'il est maté, 0 sinon.
int mateOf(int score) {
    if (score > MATE_SCORE - 1000) return (MATE_SCORE - score + 1) / 2;
    if (score < -MATE_SCORE + 1000) return -((MATE_SCORE + score + 1) / 2);
    return 0;
}

}  // namespace

extern "C" {

// À appeler une fois. ttMegabytes : taille de la table de transposition (32 suffit sur mobile).
EMSCRIPTEN_KEEPALIVE
int echecs_init(int ttMegabytes) {
    if (!g_ready) {
        initAttackTables();
        initZobrist();
        nnue::chargerIntegre();
        g_ready = true;
    }
    initTranspositionTable(size_t(ttMegabytes > 0 ? ttMegabytes : 32));
    return 1;
}

// Nouvelle partie : la table de transposition est vidée (comme sous Windows et Linux).
EMSCRIPTEN_KEEPALIVE
void echecs_new_game() {
    initTranspositionTable(32);
    oublierHistoriques();     // historiques conservés d'un coup à l'autre (HistGarde)
    g_analysedSinceAi = false;
}

// Recherche sur la dernière position de `positions`.
//   level    : 0 Débutant … 3 Avancé (comme les autres versions)
//   timeMs   : budget de l'analyse (ignoré pour un coup de l'IA : temps du niveau)
//   analysis : 1 = pleine force jusqu'à timeMs, avec progression (messages 'info')
//   request  : identifiant renvoyé dans les messages de progression
//   seed     : graine du tirage des niveaux faibles
// Renvoie un JSON : {"ok":true,"best":"e2e4","score":s,"mate":m,"depth":d,"nodes":n,"legal":k}
EMSCRIPTEN_KEEPALIVE
const char* echecs_search(const char* positions, int level, int timeMs, int analysis, int request, double seed) {
    std::ostringstream o;
    std::vector<uint64_t> hashes;
    Board pos;
    if (!g_ready || !parsePositions(positions, hashes, pos)) {
        g_out = "{\"ok\":false,\"error\":\"position\"}";
        return g_out.c_str();
    }
    std::vector<Move> legal;
    generateLegalMoves(pos, legal);
    if (legal.empty()) {
        const bool mated = pos.inCheck(pos.sideToMove);
        o << "{\"ok\":true,\"legal\":0,\"score\":" << (mated ? -MATE_SCORE : 0)
          << ",\"mate\":0,\"depth\":0,\"nodes\":0}";
        g_out = o.str();
        return g_out.c_str();
    }

    Move best;
    int score = 0, depth = 0;
    uint64_t nodes = 0;
    if (analysis) {
        g_analysedSinceAi = true;
        RapporteurRecherche rapporteur = [request](const InfoRecherche& i) {
            const int mate = i.estMat ? i.matEnCoups : 0;
            echecs_report_info(request, i.profondeur, i.scoreCp, mate, i.meilleurCoup.toUCI().c_str(),
                               double(i.noeuds), double(i.tempsMs));
        };
        SearchResult r = searchBestMove(pos, 64, timeMs > 0 ? timeMs : 1000, hashes, rapporteur);
        best = r.bestMove; score = r.score; depth = r.depthReached; nodes = r.nodes;
    } else {
        // Les niveaux faibles ne doivent pas profiter des entrées profondes laissées par
        // l'analyse continue : on repart d'une table vide (comme sous Windows et Linux).
        if (g_analysedSinceAi) { initTranspositionTable(32); g_analysedSinceAi = false; }
        srand(unsigned(uint64_t(seed)));
        int prof = 0, cp = 0;
        uint64_t nds = 0;
        best = choisirCoupMoteur(pos, hashes, Level(level < 0 ? 0 : level > 3 ? 3 : level), &prof, &nds, &cp);
        depth = prof; nodes = nds;
        score = pos.sideToMove == WHITE ? cp : -cp;   // cp est du point de vue des Blancs
    }
    if (best.from < 0) best = legal[0];

    o << "{\"ok\":true,\"best\":\"" << best.toUCI() << "\",\"score\":" << score
      << ",\"mate\":" << mateOf(score) << ",\"depth\":" << depth << ",\"nodes\":" << nodes
      << ",\"legal\":" << legal.size() << "}";
    g_out = o.str();
    return g_out.c_str();
}

}  // extern "C"
