// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "board.h"

constexpr int MATE_SCORE = 1000000;
constexpr int INF_SCORE = 2000000;

// Valeurs des pièces pour le TRI des coups (MVV-LVA) et la marge de la quiescence, pas pour
// l'évaluation : celle-ci est faite par le réseau NNUE. Ce sont les valeurs de milieu de partie
// de l'ancienne évaluation, gardées telles quelles pour ne pas changer la recherche.
constexpr int PIECE_VALUE[PIECE_NB] = { 100, 313, 355, 425, 1129, 0 };

// Évaluation du point de vue des Blancs, en centipions (réseau NNUE + finales élémentaires).
int evaluate(const Board& b);
