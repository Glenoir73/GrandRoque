// SPDX-License-Identifier: GPL-3.0-or-later
// Évaluation NNUE : voir nnue.h pour le principe.
#include "nnue.h"
#include "board.h"
#include "memoire.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <type_traits>
#include <vector>
#if defined(__AVX2__)
#include <immintrin.h>
#endif

namespace nnue {
namespace {

#include "nnue_reseau.inc"

// ---- Poids du réseau (format quantised.bin de bullet, entiers 16 bits petit-boutistes) ----
// Dimensionnés pour la plus grande architecture ; les variables g_… disent laquelle est chargée.
struct Reseau {
    alignas(64) int16_t l0w[SEAUX_ROI_MAX * ENTREES * CACHEE_MAX];  // pour l'entrée i : ses `cachee` poids sont contigus
    alignas(64) int16_t l0b[CACHEE_MAX];
    alignas(64) int16_t l1w[SEAUX_MAX * 2 * CACHEE_MAX];  // par seau : camp au trait, puis l'autre
    int16_t l1b[SEAUX_MAX];
};
// Bloc aligné sur 2 Mo, en grandes pages sous Linux (memoire.h) : les lignes de poids sont lues à
// des adresses aléatoires dans 19 Mo (1536x8k8).
Reseau& g_reseau = *static_cast<Reseau*>(memoire::allouerGrand(sizeof(Reseau)));
int g_cachee = 256;        // neurones par camp du réseau chargé
int g_seaux = 1;           // seaux de sortie (1 ou 8)
int g_seauxRoi = 1;        // seaux d'entrée selon la case du roi (1, 4 ou 8)
bool g_charge = false;
uint32_t g_version = 1;    // change à chaque chargement : invalide les tables Finny
int g_echelle = 400;

// Appelle f avec la largeur w comme constante de compilation (boucles de longueur fixe, que les
// compilateurs vectorisent entièrement). Les largeurs possibles sont vérifiées au chargement.
template <class F> inline decltype(auto) avecLargeur(int w, F&& f) {
    switch (w) {
        case 256:  return f(std::integral_constant<int, 256>{});
        case 512:  return f(std::integral_constant<int, 512>{});
        case 768:  return f(std::integral_constant<int, 768>{});
        case 1024: return f(std::integral_constant<int, 1024>{});
        case 1536: return f(std::integral_constant<int, 1536>{});
        default:   return f(std::integral_constant<int, 2048>{});
    }
}
constexpr int LARGEURS[] = {256, 512, 768, 1024, 1536, 2048};

// Configuration de la première couche pour un camp : seau d'entrée choisi par la case de son roi,
// et symétrie horizontale quand ce roi est sur les colonnes e à h (ChessBucketsMirrored de
// bullet). Avec un seul seau (réseaux sans seaux d'entrée) : ni seau ni symétrie.
struct Conf {
    uint16_t base = 0;   // 768 × seau
    uint8_t  sym = 0;    // 0, ou 7 pour retourner les colonnes (case ^ 7)
    bool operator==(const Conf& o) const { return base == o.base && sym == o.sym; }
    bool operator!=(const Conf& o) const { return !(*this == o); }
};

// Seaux de roi, pour le roi vu de son propre camp, sur la moitié a–d de l'échiquier (les colonnes
// e–h sont ramenées en d–a par la symétrie : g1 roqué devient b1, e1 devient d1). Doivent être
// identiques à DISPOSITION_ROI4 / DISPOSITION_ROI8 de nnue/entrainement/src/lib.rs (vérifié par
// core/tests/test_entrees.cpp).
//
// 4 seaux. Rangée 1 : roi roqué ou dans le coin (a–c) = 0, au centre (d) = 1 ; rangée 2 = 2 ;
// au-delà = 3 (roi actif, en général en finale).
constexpr uint8_t DISPOSITION_ROI4[] = {
    0, 0, 0, 1,     // rangée 1
    2, 2, 2, 2,     // rangée 2
    3, 3, 3, 3,     // rangée 3
    3, 3, 3, 3,     // rangée 4
    3, 3, 3, 3,     // rangée 5
    3, 3, 3, 3,     // rangée 6
    3, 3, 3, 3,     // rangée 7
    3, 3, 3, 3,     // rangée 8
};
// 8 seaux. Rangée 1 : coin et petit roque (a–b) = 0, grand roque (c) = 1, centre (d) = 2 ;
// rangée 2 : côté (a–b) = 3, centre (c–d) = 4 ; rangées 3–4 = 5 ; 5–6 = 6 ; 7–8 = 7.
constexpr uint8_t DISPOSITION_ROI8[] = {
    0, 0, 1, 2,     // rangée 1
    3, 3, 4, 4,     // rangée 2
    5, 5, 5, 5,     // rangée 3
    5, 5, 5, 5,     // rangée 4
    6, 6, 6, 6,     // rangée 5
    6, 6, 6, 6,     // rangée 6
    7, 7, 7, 7,     // rangée 7
    7, 7, 7, 7,     // rangée 8
};
// Un tableau incomplet serait complété par des zéros sans avertissement : on l'interdit.
static_assert(sizeof(DISPOSITION_ROI4) == 32 && sizeof(DISPOSITION_ROI8) == 32,
              "les dispositions de seaux de roi doivent avoir 8 rangées de 4 colonnes");

inline Conf confRoi(int pers, int ksq) {
    Conf c;
    if (g_seauxRoi == 1) return c;
    const int rel = (pers == WHITE) ? ksq : (ksq ^ 56);   // case du roi vue de son camp
    const int col = rel & 7;
    c.sym = (col > 3) ? 7 : 0;
    static constexpr int MIROIR[8] = {0, 1, 2, 3, 3, 2, 1, 0};
    const uint8_t* disposition = (g_seauxRoi == 8) ? DISPOSITION_ROI8 : DISPOSITION_ROI4;
    c.base = (uint16_t)(ENTREES * disposition[(rel >> 3) * 4 + MIROIR[col]]);
    return c;
}

inline int caseRoi(const Board& b, int camp) { return bitScanForward(b.pieces[camp][KING]); }

// Indice de l'entrée « pièce (couleur, type) sur la case » vue par le camp `pers`.
// Convention de bullet (Chess768) : 384 × (pièce adverse) + 64 × type + case, l'échiquier étant
// retourné verticalement pour le camp noir ; puis seau du roi et symétrie (Conf).
// Cases : a1 = 0, h8 = 63, comme dans le moteur.
inline int indice(int pers, int couleur, int type, int sq, Conf c) {
    return c.base + ((384 * (couleur != pers) + 64 * type + (pers == WHITE ? sq : (sq ^ 56))) ^ c.sym);
}

// Seau de sortie, comme MaterialCount<8> de bullet : (nombre de pièces − 2) / 4.
inline int seau(const Board& b) {
    if (g_seaux == 1) return 0;
    const int pieces = popCount(b.allOccupied);
    return std::clamp((pieces - 2) / (32 / SEAUX_MAX), 0, SEAUX_MAX - 1);
}

// __restrict : l'accumulateur et les poids ne se recouvrent jamais. Sans cette promesse, le
// compilateur ne vectorise pas ces boucles quand la pile est atteinte par un pointeur (une par
// fil de recherche) : l'évaluation devenait trois fois plus lente. La taille HL est un paramètre
// de modèle : chaque architecture a ses boucles de longueur fixe.
#if defined(_MSC_VER)
#define RESTREINT __restrict
#else
#define RESTREINT __restrict__
#endif
template <int HL> inline void ajouter(int16_t* RESTREINT acc, const int16_t* RESTREINT w) {
    for (int i = 0; i < HL; i++) acc[i] += w[i];
}
template <int HL> inline void retrancher(int16_t* RESTREINT acc, const int16_t* RESTREINT w) {
    for (int i = 0; i < HL; i++) acc[i] -= w[i];
}

// Mise à jour fusionnée : dst = src + Σ(ajouts) − Σ(retraits), en UN seul passage sur la mémoire
// (au lieu d'une copie puis d'un passage par pièce). Arithmétique entière sur 16 bits : le résultat
// est exactement celui des passages séparés, quel que soit l'ordre des opérations.
template <int HL> inline void majFusion(int16_t* RESTREINT dst, const int16_t* RESTREINT src,
                                        const int16_t* const* aj, int nAj,
                                        const int16_t* const* re, int nRe) {
    if (nAj == 1 && nRe == 1) {                         // coup simple
        const int16_t* RESTREINT a = aj[0]; const int16_t* RESTREINT r = re[0];
        for (int i = 0; i < HL; i++) dst[i] = (int16_t)(src[i] + a[i] - r[i]);
    } else if (nAj == 1 && nRe == 2) {                  // prise, prise en passant, promotion
        const int16_t* RESTREINT a = aj[0]; const int16_t* RESTREINT r0 = re[0];
        const int16_t* RESTREINT r1 = re[1];
        for (int i = 0; i < HL; i++) dst[i] = (int16_t)(src[i] + a[i] - r0[i] - r1[i]);
    } else if (nAj == 2 && nRe == 2) {                  // roque
        const int16_t* RESTREINT a0 = aj[0]; const int16_t* RESTREINT a1 = aj[1];
        const int16_t* RESTREINT r0 = re[0]; const int16_t* RESTREINT r1 = re[1];
        for (int i = 0; i < HL; i++) dst[i] = (int16_t)(src[i] + a0[i] + a1[i] - r0[i] - r1[i]);
    } else {                                            // cas rares : passages séparés
        if (dst != src) std::memcpy(dst, src, HL * sizeof(int16_t));
        for (int n = 0; n < nAj; n++) ajouter<HL>(dst, aj[n]);
        for (int n = 0; n < nRe; n++) retrancher<HL>(dst, re[n]);
    }
}

// Calcul complet de l'accumulateur d'un camp.
template <int HL> void rafraichirCamp(const Board& b, int16_t* acc, int pers, Conf conf) {
    std::memcpy(acc, g_reseau.l0b, HL * sizeof(int16_t));
    for (int c = 0; c < COLOR_NB; c++) {
        for (int t = 0; t < PIECE_NB; t++) {
            Bitboard bb = b.pieces[c][t];
            while (bb) {
                const int sq = popLSB(bb);        // portable (MSVC n'a pas __builtin_ctzll)
                ajouter<HL>(acc, &g_reseau.l0w[(size_t)indice(pers, c, t, sq, conf) * HL]);
            }
        }
    }
}

// SCReLU puis couche de sortie (celle du seau), exactement comme bullet l'évalue :
//   somme(clamp(x, 0, QA)² × w) / QA + biais, puis × échelle / (QA × QB).
// clamp(x)·w tient dans un int16 (|w| ≤ 127 après quantification × 64), on le multiplie ensuite
// par clamp(x) en 32 bits : c'est la forme que les compilateurs vectorisent bien.
template <int HL> int sortie(const int16_t* nous, const int16_t* eux, int s) {
    const int16_t* w = &g_reseau.l1w[s * 2 * HL];
    int64_t somme = 0;
#if defined(__AVX2__)
    // SCReLU vectorisée : x = clamp(acc, 0, QA) ; t = x × w tronqué à 16 bits (vpmullw) ; puis
    // vpmaddwd additionne les produits t × x deux à deux en 32 bits. Exactement le calcul
    // scalaire ci-dessous (mêmes troncatures, sommes entières), 16 neurones par instruction.
    // Chaque voie 32 bits reçoit au plus 2 × 255 × 32 385 ≈ 16,5 M par itération : on la vide
    // en 64 bits toutes les 64 itérations (1 024 neurones), avant tout débordement.
    const __m256i zero = _mm256_setzero_si256(), qa = _mm256_set1_epi16(QA);
    for (int bloc = 0; bloc < HL; bloc += 1024) {
        const int fin = std::min(HL, bloc + 1024);
        __m256i s0 = _mm256_setzero_si256(), s1 = _mm256_setzero_si256();
        for (int i = bloc; i < fin; i += 16) {
            const __m256i a = _mm256_min_epi16(_mm256_max_epi16(
                _mm256_loadu_si256(reinterpret_cast<const __m256i*>(nous + i)), zero), qa);
            const __m256i b = _mm256_min_epi16(_mm256_max_epi16(
                _mm256_loadu_si256(reinterpret_cast<const __m256i*>(eux + i)), zero), qa);
            const __m256i wa = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(w + i));
            const __m256i wb = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(w + HL + i));
            s0 = _mm256_add_epi32(s0, _mm256_madd_epi16(_mm256_mullo_epi16(a, wa), a));
            s1 = _mm256_add_epi32(s1, _mm256_madd_epi16(_mm256_mullo_epi16(b, wb), b));
        }
        alignas(32) int32_t v[16];
        _mm256_store_si256(reinterpret_cast<__m256i*>(v), s0);
        _mm256_store_si256(reinterpret_cast<__m256i*>(v + 8), s1);
        for (int k = 0; k < 16; k++) somme += v[k];
    }
#else
    for (int i = 0; i < HL; i++) {
        const int32_t x = std::clamp<int32_t>(nous[i], 0, QA);
        somme += (int32_t)(int16_t)(x * w[i]) * x;
    }
    for (int i = 0; i < HL; i++) {
        const int32_t x = std::clamp<int32_t>(eux[i], 0, QA);
        somme += (int32_t)(int16_t)(x * w[HL + i]) * x;
    }
#endif
    int64_t r = (somme / QA + g_reseau.l1b[s]) * g_echelle / (QA * QB);
    // Reste loin des scores de mat de la recherche
    return (int)std::clamp<int64_t>(r, -20000, 20000);
}

// ---- Pile d'accumulateurs de la recherche ----
// Chaque entrée garde, par camp, l'accumulateur (calculé à la demande), sa configuration (seau du
// roi, symétrie) et les changements de pièces depuis l'entrée précédente. Les deux camps sont
// indépendants : quand le roi d'un camp change de seau ou de côté, seul l'accumulateur de ce camp
// est recalculé entièrement ; l'autre reste incrémental.
struct Changement { uint8_t couleur, type, sq; int8_t signe; };
struct Entree {
    // (accumulateurs : dans Pile::accs, au pas de la largeur du réseau chargé)
    bool calcule[2] = {};       // [camp]
    Conf conf[2];               // [camp]
    uint8_t roi[2] = {0, 0};    // cases des rois après le coup
    int nb = 0;                 // changements depuis l'entrée précédente (2 à 4)
    Changement ch[4];
};
constexpr int PROFONDEUR_MAX = 512;   // > MAX_TAMPON de la recherche, quiescence comprise

// Table Finny : pour chaque camp et chaque configuration du roi (seau × symétrie), le dernier
// accumulateur calculé dans cette configuration et les pièces de la position correspondante.
// Quand le roi change de seau, on repart de cet accumulateur en n'ajoutant et retirant que les
// pièces qui diffèrent (souvent 4 à 8) au lieu de tout recalculer depuis les biais (≈ 32 pièces).
// Les additions 16 bits se font modulo 2¹⁶ : le résultat est exactement celui du calcul complet.
struct CaseFinny {
    alignas(64) int16_t acc[CACHEE_MAX];
    Bitboard pieces[COLOR_NB][PIECE_NB];
    uint32_t version = 0;   // ≠ g_version : case vide
};
constexpr int CONFS_MAX = SEAUX_ROI_MAX * 2;

struct Pile {
    CaseFinny finny[2][CONFS_MAX];   // [camp][configuration]
    Entree e[PROFONDEUR_MAX];
    // Accumulateurs des entrées, rangés au pas de la largeur du réseau chargé.
    alignas(64) int16_t accs[PROFONDEUR_MAX * 2 * CACHEE_MAX];
    int haut = 0;
    int debord = 0;         // coups joués au-delà de PROFONDEUR_MAX (ne devrait jamais arriver)
};

inline int16_t* accDe(Pile& p, int j, int pers) {
    return &p.accs[((size_t)j * 2 + pers) * g_cachee];
}

// Calcul complet de l'accumulateur d'un camp par la table Finny (voir CaseFinny).
template <int HL> void rafraichirFinny(Pile& p, const Board& b, int16_t* acc, int pers, Conf conf) {
    CaseFinny& f = p.finny[pers][(conf.base / ENTREES) * 2 + (conf.sym ? 1 : 0)];
    if (f.version != g_version) {
        std::memcpy(f.acc, g_reseau.l0b, HL * sizeof(int16_t));
        std::memset(f.pieces, 0, sizeof(f.pieces));
        f.version = g_version;
    }
    // Liste des pièces à ajouter et à retirer, puis des passages sur l'accumulateur de la table,
    // une addition et un retrait à la fois (l'accumulateur, 3 Ko pour 1536, reste dans le cache
    // L1). Une version « par blocs » (toutes les différences sur 64 valeurs gardées dans un tableau
    // local) n'était vectorisée que bloc par bloc, avec l'aller-retour du tableau en mémoire :
    // ≈ 15 fois plus d'instructions par ligne de poids que majFusion (14 décembre 2026).
    const int16_t* aj[32]; const int16_t* re[32]; int nAj = 0, nRe = 0;
    for (int c = 0; c < COLOR_NB; c++) {
        for (int ty = 0; ty < PIECE_NB; ty++) {
            const Bitboard avant = f.pieces[c][ty], apres = b.pieces[c][ty];
            Bitboard plus = apres & ~avant, moins = avant & ~apres;
            while (plus)  aj[nAj++] = &g_reseau.l0w[(size_t)indice(pers, c, ty, popLSB(plus), conf) * HL];
            while (moins) re[nRe++] = &g_reseau.l0w[(size_t)indice(pers, c, ty, popLSB(moins), conf) * HL];
            f.pieces[c][ty] = apres;
        }
    }
    int16_t* RESTREINT a = f.acc;
    int n = 0, m = 0;
    for (; n < nAj && m < nRe; n++, m++) {
        const int16_t* RESTREINT p = aj[n]; const int16_t* RESTREINT q = re[m];
        for (int i = 0; i < HL; i++) a[i] = (int16_t)(a[i] + p[i] - q[i]);
    }
    for (; n < nAj; n++) ajouter<HL>(a, aj[n]);
    for (; m < nRe; m++) retrancher<HL>(a, re[m]);
    std::memcpy(acc, a, HL * sizeof(int16_t));
}

// Accumulateur du camp `pers` pour la position du sommet de la pile (b).
template <int HL> void accuCamp(Pile& p, const Board& b, int pers) {
    Entree& e = p.e[p.haut];
    if (e.calcule[pers]) return;
    int k = p.haut;
    while (k > 0 && !p.e[k].calcule[pers]) k--;
    const Conf conf = e.conf[pers];
    if (p.e[k].conf[pers] != conf) {
        // Le roi a changé de seau ou de côté depuis le dernier accumulateur connu : calcul
        // complet, depuis la position courante (accéléré par la table Finny).
        rafraichirFinny<HL>(p, b, accDe(p, p.haut, pers), pers, conf);
        e.calcule[pers] = true;
        return;
    }
    // Même configuration aux deux bouts : appliquer les changements intermédiaires avec cette
    // configuration donne exactement l'accumulateur de la position finale, même si le roi est
    // passé entre-temps par un autre seau. Les entrées intermédiaires ne sont marquées calculées
    // que si elles sont dans cette configuration.
    const int16_t* prec = accDe(p, k, pers);
    for (int j = k + 1; j <= p.haut; j++) {
        Entree& d = p.e[j];
        const int16_t* aj[4]; const int16_t* re[4]; int nAj = 0, nRe = 0;
        for (int n = 0; n < d.nb; n++) {
            const Changement& c = d.ch[n];
            const int16_t* w = &g_reseau.l0w[(size_t)indice(pers, c.couleur, c.type, c.sq, conf) * HL];
            if (c.signe > 0) aj[nAj++] = w; else re[nRe++] = w;
        }
        int16_t* dst = accDe(p, j, pers);
        majFusion<HL>(dst, prec, aj, nAj, re, nRe);
        d.calcule[pers] = (d.conf[pers] == conf);
        prec = dst;
    }
    e.calcule[pers] = true;
}

// Sans seaux de roi, les deux camps sont toujours calculés ensemble et la configuration ne change
// jamais : chemin direct, sans le suivi camp par camp (≈ 12 % plus vite).
template <int HL> void accuSansRoi(Pile& p) {
    Entree& e = p.e[p.haut];
    if (e.calcule[0]) return;
    int k = p.haut;
    while (k > 0 && !p.e[k].calcule[0]) k--;
    const Conf zero;
    for (int j = k + 1; j <= p.haut; j++) {
        Entree& d = p.e[j];
        for (int pers = 0; pers < 2; pers++) {
            const int16_t* aj[4]; const int16_t* re[4]; int nAj = 0, nRe = 0;
            for (int n = 0; n < d.nb; n++) {
                const Changement& c = d.ch[n];
                const int16_t* w = &g_reseau.l0w[(size_t)indice(pers, c.couleur, c.type, c.sq, zero) * HL];
                if (c.signe > 0) aj[nAj++] = w; else re[nRe++] = w;
            }
            majFusion<HL>(accDe(p, j, pers), accDe(p, j - 1, pers), aj, nAj, re, nRe);
        }
        d.calcule[0] = d.calcule[1] = true;
    }
}

}  // namespace


size_t taillePoids(int cachee, int seaux, int seauxRoi) {
    return sizeof(int16_t) * ((size_t)seauxRoi * ENTREES * cachee + cachee + (size_t)seaux * 2 * cachee + seaux);
}

bool chargerMemoire(const void* donnees, size_t taille) {
    // L'architecture se déduit de la taille : toutes les combinaisons diffèrent de bien plus que
    // les 64 octets de bourrage de bullet.
    int hl = 0, ns = 0, nr = 0;
    for (int c : LARGEURS)
        for (int s : {1, SEAUX_MAX})
            for (int r : {1, 4, SEAUX_ROI_MAX})
                if (taille >= taillePoids(c, s, r) && taille < taillePoids(c, s, r) + 64) { hl = c; ns = s; nr = r; }
    if (!hl) return false;
    const uint8_t* p = static_cast<const uint8_t*>(donnees);
    auto lire = [&p](int16_t* dst, size_t n) {
        for (size_t i = 0; i < n; i++, p += 2) dst[i] = (int16_t)(uint16_t)(p[0] | (p[1] << 8));
    };
    lire(g_reseau.l0w, (size_t)nr * ENTREES * hl);
    lire(g_reseau.l0b, hl);
    lire(g_reseau.l1w, (size_t)ns * 2 * hl);
    lire(g_reseau.l1b, ns);
    g_cachee = hl;
    g_seaux = ns;
    g_seauxRoi = nr;
    g_charge = true;
    g_version++;
    return true;
}

int cachee() { return g_cachee; }
int seaux() { return g_seaux; }
int seauxRoi() { return g_seauxRoi; }

std::vector<int> entreesActives(const Board& b, int pers) {
    std::vector<int> r;
    const Conf conf = confRoi(pers, caseRoi(b, pers));
    for (int c = 0; c < COLOR_NB; c++)
        for (int t = 0; t < PIECE_NB; t++) {
            Bitboard bb = b.pieces[c][t];
            while (bb) r.push_back(indice(pers, c, t, popLSB(bb), conf));
        }
    return r;
}

bool chargerIntegre() {
    if (!chargerMemoire(NNUE_RESEAU_INTEGRE, sizeof(NNUE_RESEAU_INTEGRE))) return false;
    definirEchelle(NNUE_ECHELLE_INTEGREE);
    return true;
}
const char* nomIntegre() { return NNUE_NOM_INTEGRE; }

bool charger(const std::string& chemin) {
    std::ifstream f(chemin, std::ios::binary);
    if (!f) return false;
    std::vector<char> octets((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return chargerMemoire(octets.data(), octets.size());
}

bool charge() { return g_charge; }
void definirEchelle(int e) { if (e > 0) g_echelle = e; }
int  echelle() { return g_echelle; }

int evaluer(const Board& b) {
    const int s = seau(b);
    const int signe = (b.sideToMove == WHITE) ? 1 : -1;
    return avecLargeur(g_cachee, [&](auto hl) -> int {
        constexpr int HL = decltype(hl)::value;
        if (b.nnue.pile) {
            Pile& p = *static_cast<Pile*>(b.nnue.pile);
            if (p.debord == 0) {
                if (g_seauxRoi == 1) {
                    accuSansRoi<HL>(p);
                } else {
                    accuCamp<HL>(p, b, WHITE);
                    accuCamp<HL>(p, b, BLACK);
                }
                return sortie<HL>(accDe(p, p.haut, b.sideToMove), accDe(p, p.haut, 1 - b.sideToMove), s) * signe;
            }
        }
        // Plateau non suivi (interface, outils) : accumulateur recalculé en entier.
        alignas(64) static thread_local int16_t acc[2][CACHEE_MAX];
        for (int pers = 0; pers < 2; pers++) rafraichirCamp<HL>(b, acc[pers], pers, confRoi(pers, caseRoi(b, pers)));
        return sortie<HL>(acc[b.sideToMove], acc[1 - b.sideToMove], s) * signe;
    });
}

void* nouvellePile() { return new Pile(); }
void libererPile(void* p) { delete static_cast<Pile*>(p); }

void suivrePlateau(Board& b, void* pile) {
    b.nnue.pile = pile;
    if (!pile) return;
    Pile& p = *static_cast<Pile*>(pile);
    p.haut = 0;
    p.debord = 0;
    if (!g_charge) chargerIntegre();
    Entree& e = p.e[0];
    for (int pers = 0; pers < 2; pers++) {
        e.roi[pers] = (uint8_t)caseRoi(b, pers);
        e.conf[pers] = confRoi(pers, e.roi[pers]);
    }
    avecLargeur(g_cachee, [&](auto hl) {
        constexpr int HL = decltype(hl)::value;
        for (int pers = 0; pers < 2; pers++) rafraichirCamp<HL>(b, accDe(p, 0, pers), pers, e.conf[pers]);
    });
    e.calcule[0] = e.calcule[1] = true;
}
void arreterSuivi(Board& b) { b.nnue.pile = nullptr; }

void detail::apresCoup(void* pile, const Move& m, int us, int capSq) {
    Pile& p = *static_cast<Pile*>(pile);
    if (p.haut + 1 >= PROFONDEUR_MAX || p.debord) { p.debord++; return; }
    const Entree& avant = p.e[p.haut];
    Entree& e = p.e[++p.haut];
    e.calcule[0] = e.calcule[1] = false;
    e.roi[0] = avant.roi[0];
    e.roi[1] = avant.roi[1];
    const bool roque = m.isCastleKingside || m.isCastleQueenside;
    const int rang = (us == WHITE) ? 0 : 7;
    // Roque : le roi arrive en g/c quelle que soit la notation (en Chess960, m.to est la case de
    // la tour) ; capSq donne alors la case de départ de la tour (Board::makeMove).
    const int arriveeRoi = roque ? square(m.isCastleKingside ? 6 : 2, rang) : m.to;
    if (m.piece == KING) e.roi[us] = (uint8_t)arriveeRoi;
    if (g_seauxRoi > 1)
        for (int pers = 0; pers < 2; pers++) e.conf[pers] = confRoi(pers, e.roi[pers]);
    int n = 0;
    const int them = 1 - us;
    if (m.captured != NO_PIECE) e.ch[n++] = {(uint8_t)them, (uint8_t)m.captured, (uint8_t)capSq, -1};
    const PieceType pose = (m.promotion != NO_PIECE) ? m.promotion : m.piece;
    e.ch[n++] = {(uint8_t)us, (uint8_t)m.piece, (uint8_t)m.from,     -1};
    e.ch[n++] = {(uint8_t)us, (uint8_t)pose,    (uint8_t)arriveeRoi, +1};
    if (roque) {
        const int vers = square(m.isCastleKingside ? 5 : 3, rang);
        e.ch[n++] = {(uint8_t)us, (uint8_t)ROOK, (uint8_t)capSq, -1};
        e.ch[n++] = {(uint8_t)us, (uint8_t)ROOK, (uint8_t)vers,  +1};
    }
    e.nb = n;
}

void detail::apresRetrait(void* pile) {
    Pile& p = *static_cast<Pile*>(pile);
    if (p.debord) { p.debord--; return; }
    if (p.haut > 0) p.haut--;
}

}  // namespace nnue
