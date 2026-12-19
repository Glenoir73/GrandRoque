// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// ============================================================================================
// Évaluation par réseau de neurones « efficacement mis à jour » (NNUE).
//
// Architecture (doit correspondre à nnue/entrainement/src/main.rs) : réseau LINÉAIRE
//     768 entrées (pièce × couleur × case) -> N neurones par camp (256 à 2048), poids partagés par
//     les deux camps -> SCReLU -> concaténation [camp au trait, adversaire] -> 1 sortie, ou 8
//     « seaux de sortie » dont un seul sert, choisi par le nombre de pièces sur l'échiquier.
//     En option, 4 ou 8 jeux de poids d'entrée (« seaux de roi ») choisis pour chaque camp par la
//     case de son roi, avec symétrie horizontale (roi en e–h ramené en a–d).
// L'architecture du réseau chargé se déduit de la taille du fichier (quantised.bin de bullet).
// (Les architectures à couches cachées, emboîtées, à deux sorties et le petit réseau ont été
// retirées le 13 décembre 2026 : voir nnue/README.md.)
//
// Le principe NNUE : la première couche (presque tout le réseau) n'est jamais recalculée en entier
// pendant la recherche. Son résultat, l'« accumulateur » (N valeurs par camp), est mis à jour à
// chaque coup en ajoutant ou retranchant les lignes de poids des 2 à 4 pièces qui changent de case.
// Seule la couche de sortie (2 × N multiplications) est calculée à chaque évaluation.
//
// Mise à jour paresseuse : un coup joué pendant la recherche enregistre seulement ses
// changements ; l'accumulateur n'est calculé que si la position est réellement évaluée. Beaucoup
// de positions (coupures, coups illégaux) ne le sont jamais.
//
// Chaque fil de recherche (multicœur) a sa propre pile, reliée au plateau qu'il explore
// (Board::nnue, jamais recopié). Les poids du réseau, en lecture seule, sont partagés. Les
// copies de plateau (interface, autre fil) ne sont pas suivies : leur évaluation recalcule
// l'accumulateur en entier.
// ============================================================================================
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "board.h"

namespace nnue {

constexpr int ENTREES = 768;
constexpr int CACHEE_MAX = 2048; // neurones par camp : 256, 512, 768, 1024, 1536 ou 2048
constexpr int SEAUX_MAX = 8;     // seaux de sortie : 1 ou 8 (MaterialCount<8> de bullet)
constexpr int SEAUX_ROI_MAX = 8; // seaux d'entrée selon la case du roi : 1, 4 ou 8, avec symétrie
                                 // horizontale (ChessBucketsMirrored de bullet)
constexpr int QA = 255;          // quantification de la première couche
constexpr int QB = 64;           // quantification de la couche de sortie

// Taille exacte des poids dans quantised.bin (avant le bourrage à un multiple de 64 octets),
// par exemple 12 617 744 octets pour 1024x8k8.
size_t taillePoids(int cachee, int seaux, int seauxRoi = 1);

// Charge un réseau au format quantised.bin de bullet. Renvoie false (et garde l'éventuel réseau
// précédent) si le fichier est absent ou n'a pas l'une des tailles connues.
bool charger(const std::string& chemin);
bool chargerMemoire(const void* donnees, size_t taille);

// Charge le réseau intégré aux exécutables (core/engine/nnue_reseau.inc, produit par
// nnue/integrer_reseau.py) et son échelle. Appelé à l'initialisation du moteur.
bool chargerIntegre();
const char* nomIntegre();

// Architecture du réseau chargé : neurones par camp, seaux de sortie (1 ou 8), seaux de roi (1, 4 ou 8).
int cachee();
int seaux();
int seauxRoi();

// Numéros des entrées actives de la première couche pour le camp `pers` (tests : comparaison
// avec bullet). Dépend de l'architecture chargée (seaux de roi ou non).
std::vector<int> entreesActives(const Board& b, int pers);

// Un réseau est-il chargé ? (evaluate() charge le réseau intégré au premier besoin)
bool charge();

// Échelle entre la sortie du réseau et les centipions : celle utilisée à l'entraînement.
void definirEchelle(int echelle);
int  echelle();

// Évaluation du point de vue des Blancs, en centipions (même convention que evaluate()).
int evaluer(const Board& b);

// ---- Suivi incrémental pendant la recherche ----
// Une pile par fil de recherche (≈ 4 Mo, sur le tas).
void* nouvellePile();
void libererPile(void* pile);
// La recherche relie le plateau qu'elle explore à la pile de son fil : makeMove/unmakeMove de
// CE plateau tiennent alors la pile à jour. arreterSuivi() défait le lien.
void suivrePlateau(Board& b, void* pile);
void arreterSuivi(Board& b);
// Appelés par Board::makeMove / unmakeMove. Le test « plateau suivi ? » est en ligne : hors
// recherche (génération de coups, interface), le coût se réduit à un test de pointeur.
namespace detail {
// caseCapture : case de la pièce prise ; pour un roque, case de départ de la tour.
void apresCoup(void* pile, const Move& m, int couleurJoueur, int caseCapture);
void apresRetrait(void* pile);
}
inline void apresCoup(const Board* b, const Move& m, int couleurJoueur, int caseCapture) {
    if (b->nnue.pile) detail::apresCoup(b->nnue.pile, m, couleurJoueur, caseCapture);
}
inline void apresRetrait(const Board* b) {
    if (b->nnue.pile) detail::apresRetrait(b->nnue.pile);
}

}  // namespace nnue
