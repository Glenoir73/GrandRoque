// SPDX-License-Identifier: GPL-3.0-or-later
// Évaluation d'une position : réseau de neurones NNUE (nnue.cpp), plus une connaissance des
// finales élémentaires que le réseau n'a pas pu apprendre (ses données d'entraînement excluent
// les positions où un mat est annoncé) : sans elle, le moteur ne savait pas mater avec fou et
// cavalier (nulle par répétition, mesuré).
//
// L'ancienne évaluation écrite à la main (811 paramètres réglés par tuning Texel) a été retirée :
// le réseau la bat de plusieurs centaines d'Elo.
#include "eval.h"
#include "nnue.h"

#include <algorithm>
#include <cstdlib>
#include <mutex>

// ============================================================================================
// Finales élémentaires
//
// La recherche seule ne suffit pas à gagner les finales les plus simples : avec une dame
// d'avance, toutes les positions valent « +9 » tant que le mat est hors de portée, et le moteur
// tourne en rond jusqu'à la répétition. Deux connaissances corrigent cela :
//
//  1. « Mop-up » : quand un camp n'a plus de pions ni plus d'une pièce mineure et que l'autre
//     a une avance décisive, on récompense le roi adverse poussé vers le bord et le rapprochement
//     des deux rois. Avec fou + cavalier, on vise l'un des deux coins de la couleur du fou (le mat
//     est impossible dans les autres).
//  2. Roi + pion contre roi : table exacte (gain ou nulle) calculée une fois au premier usage,
//     par analyse rétrograde, en quelques millisecondes et sans fichier.
// ============================================================================================
namespace {

int distanceRois(int a, int b) {           // distance de Manhattan
    return std::abs(fileOf(a) - fileOf(b)) + std::abs(rankOf(a) - rankOf(b));
}
int distanceRoi(int a, int b) {            // distance « roi » (Tchebychev)
    return std::max(std::abs(fileOf(a) - fileOf(b)), std::abs(rankOf(a) - rankOf(b)));
}
int distanceAuCentre(int sq) {             // 0 au centre, 6 dans un coin
    const int f = fileOf(sq), r = rankOf(sq);
    return std::max(3 - f, f - 4) + std::max(3 - r, r - 4);
}

// ---------- Table roi + pion contre roi ----------
// Position normalisée : le camp fort est « blanc », son pion monte, et il est sur les colonnes
// a à d (symétrie). Index : trait (2) × roi fort (64) × roi faible (64) × pion (24 cases :
// colonnes a-d, rangées 2 à 7).
enum : uint8_t { KPK_INCONNU = 0, KPK_NULLE = 1, KPK_GAIN = 2, KPK_INVALIDE = 3 };
uint8_t g_kpk[2 * 64 * 64 * 24];

inline int kpkIndex(int trait, int fort, int faible, int pion) {
    const int p = (rankOf(pion) - 1) * 4 + fileOf(pion);
    return ((trait * 64 + fort) * 64 + faible) * 24 + p;
}
inline bool attaqueParPion(int pion, int sq) {     // le pion (qui monte) attaque-t-il sq ?
    if (rankOf(sq) != rankOf(pion) + 1) return false;
    return std::abs(fileOf(sq) - fileOf(pion)) == 1;
}

void construireKpk() {
    // 1. Positions illégales et résultats immédiats
    for (int t = 0; t < 2; t++)
    for (int fort = 0; fort < 64; fort++)
    for (int faible = 0; faible < 64; faible++)
    for (int r = 1; r <= 6; r++)
    for (int f = 0; f < 4; f++) {
        const int pion = square(f, r);
        uint8_t& v = g_kpk[kpkIndex(t, fort, faible, pion)];
        if (fort == faible || fort == pion || faible == pion || distanceRoi(fort, faible) <= 1 ||
            (t == 0 && attaqueParPion(pion, faible))) { v = KPK_INVALIDE; continue; }
        v = KPK_INCONNU;
        if (t == 0) {
            // Au fort de jouer : promotion immédiate et sûre ?
            const int promo = pion + 8;
            if (r == 6 && promo != fort && promo != faible &&
                (distanceRoi(faible, promo) > 1 || distanceRoi(fort, promo) <= 1))
                v = KPK_GAIN;
        } else {
            // Au faible de jouer : pat, ou prise du pion non défendu ?
            bool coup = false;
            Bitboard bb = KING_ATTACKS[faible];
            while (bb) {
                const int to = popLSB(bb);
                if (distanceRoi(to, fort) <= 1 || attaqueParPion(pion, to)) continue;
                if (to == pion) { v = KPK_NULLE; break; }   // pion non défendu (sinon exclu ci-dessus)
                coup = true;
            }
            if (v == KPK_INCONNU && !coup) v = KPK_NULLE;   // pat
        }
    }
    // 2. Propagation jusqu'à stabilité
    for (bool change = true; change; ) {
        change = false;
        for (int t = 0; t < 2; t++)
        for (int fort = 0; fort < 64; fort++)
        for (int faible = 0; faible < 64; faible++)
        for (int r = 1; r <= 6; r++)
        for (int f = 0; f < 4; f++) {
            const int pion = square(f, r);
            uint8_t& v = g_kpk[kpkIndex(t, fort, faible, pion)];
            if (v != KPK_INCONNU) continue;
            if (t == 0) {
                // Fort au trait : gagne si UN coup mène à un gain
                bool gain = false;
                Bitboard bb = KING_ATTACKS[fort];
                while (bb && !gain) {
                    const int to = popLSB(bb);
                    if (to == pion || distanceRoi(to, faible) <= 1) continue;
                    gain = g_kpk[kpkIndex(1, to, faible, pion)] == KPK_GAIN;
                }
                if (!gain && r < 6 && pion + 8 != fort && pion + 8 != faible) {
                    gain = g_kpk[kpkIndex(1, fort, faible, pion + 8)] == KPK_GAIN;
                    if (!gain && r == 1 && pion + 16 != fort && pion + 16 != faible)
                        gain = g_kpk[kpkIndex(1, fort, faible, pion + 16)] == KPK_GAIN;
                }
                if (gain) { v = KPK_GAIN; change = true; }
            } else {
                // Faible au trait : perdu si TOUS ses coups mènent à un gain du fort
                bool tousGain = true, inconnu = false;
                Bitboard bb = KING_ATTACKS[faible];
                while (bb) {
                    const int to = popLSB(bb);
                    if (to == pion || distanceRoi(to, fort) <= 1 || attaqueParPion(pion, to)) continue;
                    const uint8_t s = g_kpk[kpkIndex(0, fort, to, pion)];
                    if (s == KPK_INCONNU) inconnu = true;
                    else if (s != KPK_GAIN) tousGain = false;
                }
                if (tousGain && !inconnu) { v = KPK_GAIN; change = true; }
                else if (!tousGain) { v = KPK_NULLE; change = true; }
            }
        }
    }
    // 3. Ce qui reste indéterminé est nul (aucun gain forcé)
    for (uint8_t& v : g_kpk) if (v == KPK_INCONNU) v = KPK_NULLE;
}

// Résultat exact de roi + pion contre roi : vrai si le camp du pion gagne.
bool kpkGagne(int roiFort, int roiFaible, int pion, bool fortBlanc, bool fortAuTrait) {
    static std::once_flag once;
    std::call_once(once, construireKpk);
    if (!fortBlanc) { roiFort ^= 56; roiFaible ^= 56; pion ^= 56; }   // le pion monte toujours
    if (fileOf(pion) > 3) { roiFort ^= 7; roiFaible ^= 7; pion ^= 7; } // colonnes a-d
    return g_kpk[kpkIndex(fortAuTrait ? 0 : 1, roiFort, roiFaible, pion)] == KPK_GAIN;
}

// Score des finales élémentaires, du point de vue des Blancs. `traite` passe à vrai quand la
// position est entièrement jugée ici (le score remplace alors l'évaluation normale).
int finaleElementaire(const Board& b, bool& traite) {
    traite = false;
    // Voie rapide (presque toutes les positions) : les deux camps ont des pions, aucune des
    // finales ci-dessous n'est possible.
    if (b.pieces[WHITE][PAWN] && b.pieces[BLACK][PAWN]) return 0;
    const int nbPions[2] = { popCount(b.pieces[WHITE][PAWN]), popCount(b.pieces[BLACK][PAWN]) };
    int mineures[2], majeures[2], materiel[2];
    for (int c = 0; c < 2; c++) {
        mineures[c] = popCount(b.pieces[c][KNIGHT]) + popCount(b.pieces[c][BISHOP]);
        majeures[c] = popCount(b.pieces[c][ROOK]) + popCount(b.pieces[c][QUEEN]);
        materiel[c] = 320 * popCount(b.pieces[c][KNIGHT]) + 330 * popCount(b.pieces[c][BISHOP]) +
                      500 * popCount(b.pieces[c][ROOK]) + 900 * popCount(b.pieces[c][QUEEN]);
    }
    const int roi[2] = { bitScanForward(b.pieces[WHITE][KING]), bitScanForward(b.pieces[BLACK][KING]) };

    // Roi + pion contre roi : verdict exact
    if (materiel[WHITE] + materiel[BLACK] == 0 && nbPions[WHITE] + nbPions[BLACK] == 1) {
        const int fort = nbPions[WHITE] ? WHITE : BLACK;
        const int pion = bitScanForward(b.pieces[fort][PAWN]);
        traite = true;
        if (!kpkGagne(roi[fort], roi[fort ^ 1], pion, fort == WHITE, b.sideToMove == fort))
            return 0;
        // Gagné : une valeur de dame, plus l'avance du pion, pour que le moteur le pousse
        const int avance = fort == WHITE ? rankOf(pion) : 7 - rankOf(pion);
        const int s = 900 + 30 * avance - 2 * distanceRoi(roi[fort], pion);
        return fort == WHITE ? s : -s;
    }

    // Mop-up : un camp sans pions, avec au plus une pièce mineure, face à une avance décisive
    for (int faible = 0; faible < 2; faible++) {
        const int fort = faible ^ 1;
        if (nbPions[faible] || majeures[faible] || mineures[faible] > 1) continue;
        if (materiel[fort] - materiel[faible] < 400) continue;
        int bonus;
        const bool fouCavalier = !nbPions[fort] && !majeures[fort] && materiel[faible] == 0 &&
                                 popCount(b.pieces[fort][BISHOP]) == 1 && popCount(b.pieces[fort][KNIGHT]) == 1;
        if (fouCavalier) {
            // Mat seulement dans un coin de la couleur du fou : on y conduit le roi adverse.
            // |7 - colonne - rangée| vaut 7 dans les coins a1 et h8 (cases sombres) et 0 dans
            // a8 et h1 ; |colonne - rangée| fait l'inverse, pour un fou de cases claires. La
            // pente doit être FORTE (plus d'un pion par pas) : le roi adverse se réfugie dans le
            // mauvais coin, et seul un gain net à chaque pas guide la manœuvre qui l'en chasse.
            const int fou = bitScanForward(b.pieces[fort][BISHOP]);
            const int cav = bitScanForward(b.pieces[fort][KNIGHT]);
            const bool fouSombre = ((fileOf(fou) + rankOf(fou)) & 1) == 0;   // a1 est sombre
            const int f = fileOf(roi[faible]), r = rankOf(roi[faible]);
            const int bonCoin = fouSombre ? std::abs(7 - f - r) : std::abs(f - r);   // 0..7
            bonus = 120 * bonCoin + 20 * distanceAuCentre(roi[faible]) +
                    10 * (14 - distanceRois(roi[fort], roi[faible])) +
                    5 * (7 - distanceRoi(cav, roi[faible]));
        } else {
            bonus = 20 * distanceAuCentre(roi[faible]) + 8 * (14 - distanceRois(roi[fort], roi[faible]));
        }
        // Note complète, sans le réseau : le matériel (pions compris) plus le guidage. Le réseau
        // n'a jamais vu ces positions (ses données excluent les mats annoncés) et ses variations
        // noyaient le guidage : le mat fou + cavalier échouait par répétition (mesuré).
        traite = true;
        const int s = materiel[fort] - materiel[faible] + 100 * nbPions[fort] + bonus;
        return fort == WHITE ? s : -s;
    }
    return 0;
}

}  // namespace

int evaluate(const Board& b) {
    // Le réseau est compilé dans l'exécutable ; on le charge au premier besoin si
    // l'initialisation du moteur ne l'a pas déjà fait (tests, outils).
    if (!nnue::charge()) nnue::chargerIntegre();
    bool jugee = false;
    const int finale = finaleElementaire(b, jugee);
    if (jugee) return finale;   // roi + pion contre roi (exact), ou mat à forcer (guidage)
    // (Atténuation selon la règle des 50 coups, × (200 − n) / 200, essayée le 19 décembre 2026 :
    // +1,6 ± 4,3 Elo en 10 538 parties, non concluant. Non retenue.)
    return nnue::evaluer(b);
}
