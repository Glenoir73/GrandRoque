// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Tables de finales Syzygy (bibliothèque Fathom, licence MIT, dans fathom/).
//
// Compilées seulement si GRANDROQUE_SYZYGY est défini (adaptateur UCI Linux et Windows : voir
// uci/build.sh). Ailleurs (web, Android, applications), ces fonctions sont des coquilles vides
// qui répondent « pas de table » : aucun autre fichier de compilation n'a besoin de changer.
#include <string>
#include <vector>
#include "board.h"

namespace syzygy {

// Note d'une position gagnée ou perdue selon les tables : au-dessus de toute évaluation (le
// réseau est borné à ±20 000) et en dessous des scores de mat de la recherche.
constexpr int SCORE_TB = 25000;

#ifdef GRANDROQUE_SYZYGY

// Charge les tables du dossier (plusieurs dossiers séparés par « : », ou « ; » sous Windows).
// Rend le plus grand nombre de pièces couvert (0 : aucune table trouvée, ou chemin vide).
int initialiser(const std::string& chemin);
int piecesMax();                  // 0 si aucune table

// Résultat pour le camp au trait d'une position de la recherche : 2 gagné, 1 gagné mais nul par
// la règle des 50 coups, 0 nul, −1 perdu mais sauvé par les 50 coups, −2 perdu. Faux si la table
// ne répond pas (trop de pièces, roques possibles, compteur des 50 coups non nul…).
bool sonderWdl(const Board& b, int& wdl);

// À la racine : ne garde que les coups qui conservent le meilleur résultat ; parmi eux, le plus
// rapide vers le prochain coup de pion ou prise s'ils gagnent, le plus lent s'ils perdent.
// Faux (coups inchangés) si la position n'est pas dans les tables. Pas multi-fil : un seul appel
// par recherche, depuis le fil principal.
bool filtrerRacine(const Board& b, std::vector<Move>& coups, int& wdl);

#else

inline int initialiser(const std::string&) { return 0; }
inline int piecesMax() { return 0; }
inline bool sonderWdl(const Board&, int&) { return false; }
inline bool filtrerRacine(const Board&, std::vector<Move>&, int&) { return false; }

#endif

} // namespace syzygy
