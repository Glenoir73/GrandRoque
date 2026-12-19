// SPDX-License-Identifier: GPL-3.0-or-later
// game.h — Etat d'une partie et regles du jeu, independamment de toute interface.
//
// Ce fichier ne contient AUCUN appel Windows : c'est volontaire. Toute la logique de partie
// (coups legaux, annulation, notation, detection de fin de partie, niveaux de difficulte) vit
// ici en C++ portable, et peut donc etre compilee et testee sous Linux avec g++ aussi bien que
// sous Visual Studio. Les interfaces (desktop/ui/AppCore.cpp, Android) se contentent de lire cet etat
// et de le dessiner.
#pragma once
#include "../engine/board.h"
#include "../engine/search.h"
#include <string>
#include <vector>

// ===== Niveaux de difficulte =====
// Memes reglages que la version web, mesures contre Stockfish : chaque niveau combine un budget
// de temps, un bridage de force (skill) et un PLAFOND DE PROFONDEUR. Le plafond est necessaire
// car sur un PC de bureau le moteur atteint en 100 ms une profondeur qu'il ne verrait jamais
// dans un navigateur : sans lui, le niveau "debutant" battait Lichess niveau 2 systematiquement.
enum class Level { Debutant = 0, Facile = 1, Moyen = 2, Avance = 3 };

struct LevelConfig {
    const char* nom;
    int timeMs;     // limite dure de reflexion
    int skill;      // 0 = tres faible, 100 = meilleur coup
    int depthCap;
    int tempsSoupleMs = 0;  // limite souple (gestion du temps), 0 = aucune : voir searchBestMove
};

const LevelConfig& levelConfig(Level l);

// ===== Etat de fin de partie =====
enum class GameState {
    EnCours,
    MatBlancsGagnent,
    MatNoirsGagnent,
    Pat,
    NulleRepetition,
    NulleCinquanteCoups,
    NulleMaterielInsuffisant
};

bool estTermine(GameState s);
std::string libelleEtat(GameState s);

// Un coup joue, avec tout ce qu'il faut pour le defaire proprement.
struct PlayedMove {
    Move move;
    Undo undo;
    std::string notation;   // notation algebrique ("Cf3", "exd5", "O-O", "Dh4#")
    int evalApres;          // score en centipions, du point de vue des BLANCS
};

class Game {
public:
    Game();

    // Appele une seule fois au demarrage du programme (tables d'attaque, Zobrist, table de
    // transposition). Idempotent.
    static void initEngineOnce();

    void nouvellePartie(Color couleurJoueur);

    // Nouvelle partie depuis une position FEN (« Coller une position » des versions de bureau,
    // resynchronisation d'une partie en ligne). Rend false — et ne touche a rien — si la FEN
    // est illisible ou si un camp n'a pas exactement un roi.
    bool nouvellePartieDepuisFEN(const std::string& fen, Color couleurJoueur);

    // Position de depart de la partie en cours (la position initiale, ou celle de la FEN).
    const std::string& fenDepart() const { return m_fenDepart; }

    // --- Lecture de l'etat ---
    const Board& board() const { return m_board; }
    Color sideToMove() const { return m_board.sideToMove; }
    Color couleurJoueur() const { return m_couleurJoueur; }
    bool auJoueur() const { return m_board.sideToMove == m_couleurJoueur; }
    GameState etat() const { return m_etat; }
    Level niveau() const { return m_niveau; }
    void setNiveau(Level l) { m_niveau = l; }

    const std::vector<PlayedMove>& historique() const { return m_joues; }
    const std::vector<Move>& coupsLegaux() const { return m_legaux; }

    // Score courant en centipions du point de vue des BLANCS (positif = avantage blanc).
    int evaluation() const { return m_eval; }
    void setEvaluation(int cp) { m_eval = cp; }

    // Case du roi en echec, ou -1.
    int caseEchec() const;

    // Coups legaux partant d'une case donnee (pour surligner les destinations possibles).
    std::vector<Move> coupsDepuis(int from) const;

    // --- Modification de l'etat ---
    // Joue le coup indique (qui doit figurer dans coupsLegaux()). Met a jour notation,
    // historique de hachage et etat de fin de partie.
    void jouer(const Move& m);

    // Cherche un coup legal from->to. promotion peut valoir NO_PIECE si le coup n'est pas une
    // promotion. Retourne false si aucun coup ne correspond.
    bool trouverCoup(int from, int to, PieceType promotion, Move& out) const;

    // Vrai si un coup from->to serait une promotion (il faut alors demander la piece au joueur).
    bool estPromotion(int from, int to) const;

    // Annule un demi-coup. Retourne false si l'historique est vide.
    bool annulerDemiCoup();

    // Vrai si le JOUEUR HUMAIN a deja joue au moins un coup : c'est la seule situation ou
    // l'annulation a un sens. Quand l'ordinateur a les Blancs et vient d'ouvrir, il n'y a
    // rien a annuler du point de vue du joueur, meme si l'historique n'est pas vide.
    bool peutAnnuler() const;

    // Annule jusqu'a redonner le trait au joueur (donc 1 ou 2 demi-coups). Vrai si quelque
    // chose a ete annule. Fonctionne aussi apres un mat, contrairement a la premiere version
    // web ou le bouton restait grise une fois la partie finie.
    bool annulerCoupJoueur();

    // Historique des hachages, tel qu'attendu par searchBestMove().
    const std::vector<uint64_t>& hashHistory() const { return m_hashes; }

private:
    void rafraichir();          // recalcule coups legaux + etat de fin de partie
    std::string notationDe(const Move& m);   // a appeler AVANT de jouer le coup

    Board m_board;
    std::vector<uint64_t> m_hashes;
    std::vector<PlayedMove> m_joues;
    std::vector<Move> m_legaux;
    GameState m_etat = GameState::EnCours;
    Color m_couleurJoueur = WHITE;
    Level m_niveau = Level::Moyen;
    int m_eval = 0;
    std::string m_fenDepart;
};

// ===== Notation, hors de la classe Game =====
//
// Extraites de Game parce que la partie EN LIGNE n'a pas de Game : la position vient du
// serveur, et il faut pourtant la meme notation que celle affichee en solo.
//
// Notation algebrique d'un coup. 'legaux' doit etre la liste des coups legaux de 'b', elle
// sert a la desambiguisation ("Cbd2"). 'b' est restauree a l'identique avant de rendre.
std::string notationCoup(Board& b, const std::vector<Move>& legaux, const Move& m);

// Retrouve la suite de coups qui mene de 'avant' a la position decrite par 'fenApres'.
//
// POURQUOI DEDUIRE PLUTOT QUE RECEVOIR : le serveur ne conserve aucune liste de coups, il ne
// transmet qu'une position. Mais le moteur local sait enumerer les coups legaux : on les
// essaie tous et on garde celui qui reproduit exactement la position recue. Le resultat n'est
// donc pas une approximation tiree d'une comparaison de cases — c'est le coup verifie contre
// la position du serveur, roque, prise en passant et promotion compris.
//
// 'profondeurMax' couvre le cas ou deux coups arrivent entre deux sondages (le notre, puis la
// reponse immediate de l'adversaire). Rend false si aucune suite ne correspond : l'appelant
// doit alors renoncer a l'historique plutot qu'inventer un coup.
bool deduireCoups(const Board& avant, const std::string& fenApres,
                  std::vector<Move>& coups, int profondeurMax = 2);

// ===== Fin de partie, deduite de la POSITION =====
//
// Le serveur de jeu en ligne ne transmet que le vainqueur, jamais la cause. « Vous perdez »
// ne dit pourtant pas comment, et un joueur veut lire « Echec et mat ». La position finale
// suffit a le determiner : plus aucun coup legal signifie mat ou pat.
//
// Determiner le camp ICI, et non chez l'appelant, n'est pas un detail : le drapeau « a mon
// tour » du serveur retombe a faux pour les DEUX joueurs une fois la partie finie, si bien
// qu'un client qui s'y fierait annoncerait le mauvais vainqueur.
enum class CauseFin { Aucune, MatBlancsGagnent, MatNoirsGagnent, Pat };

// 'legaux' doit etre la liste des coups legaux de 'b'. Elle est passee plutot que recalculee :
// les appelants l'ont deja sous la main, et la regenerer a chaque image serait du gaspillage.
CauseFin causeDeFin(const Board& b, const std::vector<Move>& legaux);

// Choisit le coup du moteur pour la position courante, selon le niveau. Bloquant : a appeler
// depuis un thread de travail, jamais depuis le thread d'interface.
// depthReached / nodes / scoreCp (optionnels) renseignent des diagnostics.
Move choisirCoupMoteur(Board b, const std::vector<uint64_t>& hashes, Level niveau,
                       int* depthReached = nullptr, uint64_t* nodes = nullptr,
                       int* scoreCp = nullptr);

// Retrouve le coup LEGAL correspondant a une notation UCI (« e2e4 », « e7e8q »).
//
// Pourquoi passer par la liste des coups legaux plutot que de construire un Move a partir des
// deux cases : un Move porte bien plus que son depart et son arrivee — piece deplacee, piece
// capturee, prise en passant, roque, poussee double. Les deduire a la main, c'est reecrire la
// generation de coups et se tromper sur les cas rares. La liste legale les porte deja.
//
// Rend false si la notation est malformee ou si le coup n'est pas legal dans cette position.
// L'adaptateur UCI s'en sert pour rejouer la suite de coups que l'interface lui envoie, et un
// coup refuse doit l'etre bruyamment : accepter un coup illegal desynchroniserait le moteur de
// l'interface pour le reste de la partie.
bool coupDepuisUCI(const Board& position, const std::string& uci, Move& coup);

// Evaluation rapide de la position (profondeur limitee), du point de vue des BLANCS.
// Sert a remettre la barre de score a jour apres une annulation.
int evaluerPosition(Board b, const std::vector<uint64_t>& hashes);
