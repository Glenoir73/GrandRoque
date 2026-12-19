// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "board.h"
#include <string>

// ===== Bibliotheque d'ouvertures =====
//
// POURQUOI ?
// Recalculer les 10 premiers coups a chaque partie coute du temps pour un resultat souvent
// mediocre : les ouvertures demandent des connaissances positionnelles a long terme qu'une
// recherche a 11 coups ne peut pas decouvrir. Une bibliotheque donne des debuts de partie
// sains instantanement, et evite de repeter les memes imprecisions.
//
// FORMAT DU FICHIER (texte, une ligne par position) :
//   <FEN sans les compteurs> <coup1> <coup2> ...
// Exemple :
//   rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - e2e4 d2d4 g1f3 c2c4
// Les coups sont au format UCI. Un coup est tire au hasard parmi ceux proposes, ce qui varie
// les parties au lieu de rejouer toujours la meme ligne.

// Charge la bibliotheque depuis un fichier. Retourne le nombre de positions chargees (0 si
// le fichier est absent : le moteur fonctionne alors normalement, sans bibliotheque).
int loadOpeningBook(const std::string& path);

// Meme chose depuis le contenu deja en memoire (utilise par la version WebAssembly, qui n'a
// pas d'acces direct au systeme de fichiers).
int loadOpeningBookFromString(const std::string& content);

// Cherche un coup de bibliotheque pour la position courante.
// Retourne un coup valide, ou un Move avec from == -1 si la position n'est pas dans le livre.
// Le coup retourne est toujours verifie comme legal avant d'etre renvoye.
Move probeOpeningBook(Board& b);

// Nombre de positions actuellement en memoire.
int openingBookSize();
