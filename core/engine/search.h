// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "board.h"
#include <atomic>
#include <cstdint>
#include <functional>
#include <vector>

struct SearchResult {
    Move bestMove;
    int score = 0;
    int depthReached = 0;
    uint64_t nodes = 0;
};

// Rapport d'une profondeur ACHEVEE, pour qui veut suivre la recherche pendant qu'elle tourne.
//
// L'adaptateur UCI s'en sert pour emettre ses lignes « info depth ... score ... pv ... » : un
// moteur qui ne les emet pas est utilisable, mais aveugle — ni Arena ni Cute Chess ne peuvent
// alors montrer ce qu'il pense, et une recherche qui part de travers ne se voit qu'a la fin.
//
// Le rapporteur est appele DEPUIS LE FIL DE RECHERCHE, une fois par profondeur terminee, et
// jamais pour une profondeur interrompue : un resultat partiel n'a pas de sens a afficher.
// Il doit rendre la main vite — ecrire une ligne, pas calculer.
struct InfoRecherche {
    int      profondeur = 0;
    uint64_t noeuds = 0;
    int      tempsMs = 0;
    Move     meilleurCoup;
    std::vector<Move> variante;   // variante principale (commence par meilleurCoup)
    // Le score du point de vue du camp au trait, en centipions. Quand estMat vaut true, c'est
    // matEnCoups qui compte : positif si le camp au trait mate, negatif s'il est mate.
    int      scoreCp = 0;
    bool     estMat = false;
    int      matEnCoups = 0;
};

using RapporteurRecherche = std::function<void(const InfoRecherche&)>;

enum TTFlag { TT_EXACT, TT_ALPHA, TT_BETA };



// Paramètres de la recherche (recherche.inc), en centipions à l'échelle des notes du réseau ;
// statistiques sur ±16384 ; réductions en centièmes de niveau. Chaque champ est une option UCI
// (parametresReglables), réglée par SPSA (nnue/spsa_parametres.txt). Jusqu'au 14 décembre 2026,
// ces options s'appelaient R2… (« recherche 2 ») : nnue/spsa.py traduit les anciens noms.
// Valeurs : SPSA du 12 décembre 2026, options du 13 décembre (correction de l'évaluation,
// vérification du coup nul, ajustement a posteriori, tri des échecs : +17,3 ± 8,2 Elo, H1),
// second SPSA (13-14 décembre, 909 itérations : +27,6 ± 10,4 Elo, H1), puis troisième SPSA avec
// le réseau 1536 (14-16 décembre, ≈ 1800 itérations : +7,9 ± 4,8 Elo, H1, 5984 parties). Valeurs
// d'origine entre crochets.
struct MargesRecherche {
    // Racine et gestion du temps
    int aspiration = 45;     // demi-largeur de la fenêtre d'aspiration
    int aspCroissance = 191; // fenêtre × aspCroissance / 100 après un échec (0 = fenêtre complète)
    int tbLimite = 7;        // tables de finales : nombre maximal de pièces pour les consulter
    // Gestion du temps (uci/main.cpp et searchBestMove). TempsCoups 30 → 25 et TempsProchaine
    // 50 → 65 le 14 déc. (ensemble : +30,2 ± 10,3 Elo, H1 ; seuls : +11,8 et +14,4).
    int tempsCoups = 23;     // limite souple = restant / tempsCoups + increment × tempsInc / 100
    int tempsInc = 87;
    int tempsDur = 329;      // limite dure = souple × tempsDur / 100 (au plus le tiers du restant)
    int tempsProchaine = 71; // entre deux profondeurs : pas de nouvelle profondeur après souple × facteur × %
    // Facteur de la limite souple entre deux profondeurs (searchBestMove), en % : selon la
    // stabilité du meilleur coup (0 à 4 profondeurs inchangé), la part des nœuds qu'il prend
    // (× (PartBase − part) × PartPente, borné à [0,5 ; 2]) et la baisse du score
    // (× 1 + baisse / ScoreDiv, borné à [ScoreMin ; ScoreMax]).
    // SPSA du temps (19 décembre 2026, 30 000 parties à 8+0.08) : +29,3 ± 10,5 Elo en SPRT (H1).
    int tempsStab0 = 206, tempsStab1 = 156, tempsStab2 = 112, tempsStab3 = 92, tempsStab4 = 81;
    int tempsPartBase = 154, tempsPartPente = 145;
    int tempsScoreDiv = 262, tempsScoreMin = 86, tempsScoreMax = 166;
    // Recherche
    int desactiver = 0;      // diagnostic : composantes désactivées (bits, voir recherche.inc ; 0 en jeu)
    int rfpMarge = 48, rfpProf = 7;                                  // [80, 9]
    int razBase = 435, razPente = 261;                               // [400, 250]
    int nulBase = 82, nulPente = 31, nulDiv = 192;                   // [300, 20, 200]
    int nulVerif = 13;       // vérification du coup nul à partir de cette profondeur (0 = jamais)
    int iirProf = 3;                                                 // [6]
    int lmpBase = 5, lmpPente = 175, lmpSansAmel = 94;               // [7, 154, 100]
    int probMarge = 212;                                             // [200]
    int futPrise = 275, futPrisePente = 243;                         // [250, 200]
    int seePrise = 165, seeCalme = 25;                               // [180, 25]
    int futBase = 56, futPente = 55;                                 // [100, 100]
    // Extension double : marge fixée à 0 le 16 décembre (le SPSA l'a laissée à 0 de bout en bout)
    int singProf = 5, singMarge = 18, doubleMax = 6;                 // [6, 16, 6]
    int lmrCut = 188, lmrPv = 139, lmrAmeliore = 16, lmrTtPrise = 91, lmrCoupures = 20;  // [150, 100, 50, 100, 100]
    int lmrEchec = 71, lmrDecal = 964, lmrDiv = 173;                 // [50, 4000, 130]
    int postMarge = 209;     // ajustement a posteriori : un niveau de moins si les deux évaluations statiques dépassent cette somme
    int histBonus = 250, histBonusMax = 2057, histMalus = 319, histMalusMax = 540;    // [160, 1600, 250, 1300]
    int echecTri = 8553;     // bonus de tri d'un coup calme qui donne échec (0 = non)
    int qsFut = 154, qsSee = 58;                                     // [150, 50]
    // Essais du 20 décembre 2026 (idées de Stockfish, Halogen ; 0 = désactivé) :
    int cuckoo = 0;          // répétition évitable au coup suivant (algorithme « cuckoo ») : note ≥ nulle
    int ttGenMarge = 0;      // coupure TT généralisée : borne basse ≥ beta + marge, profondeur ≥ prof − ttGenProf
    int ttGenProf = 5;
    int ttPrudence = 0;      // pas de coupure TT si la position s'est déjà vue ou si la règle des 50 coups approche
    int coupureDouce = 0;    // note d'une coupure bêta ramenée vers beta : (note × prof + beta) / (prof + 1)
};
MargesRecherche margesRecherche();

// Paramètres réglables : nom de l'option UCI, champ, bornes. L'interface UCI les déclare et les
// lit tous de la même façon ; nnue/spsa.py les fait varier.
struct ParamReglable { const char* nom; int MargesRecherche::* champ; int min, max; };
const ParamReglable* parametresReglables(int& nombre);
void definirMargesRecherche(const MargesRecherche& m);

// Nombre de fils de recherche (multicœur, « Lazy SMP ») pour searchBestMove. 1 par défaut.
// searchAllRootMoves (niveaux bridés) reste toujours sur un seul fil. Sans effet en WebAssembly.
void definirNombreFils(int n);

// Limite de nœuds des recherches suivantes (« go nodes N » d'UCI), 0 = aucune. La recherche
// s'arrête dès que le fil principal a visité N nœuds et garde la dernière profondeur complète.
void definirLimiteNoeuds(uint64_t n);

// Qualité du tri (fil principal, cumulée depuis remettreStatsTri) : coupures bêta, dont au premier
// coup essayé, et somme des rangs (0 = premier coup) des coups qui ont coupé.
// Pour les coupures dues à un coup calme : dont au premier coup calme essayé, et somme de leurs
// rangs parmi les coups calmes (0 = premier calme). Mesure le tri des coups calmes seul.
struct StatsTri { uint64_t coupures, premier, rangs, calmes, calmesPremier, calmesRangs; };
StatsTri statsTri();
uint64_t tbHits();          // positions résolues par les tables de finales (dernière recherche, fil principal)
void remettreStatsTri();
// Nouvelle partie : les historiques conservés d'un coup à l'autre repartent de zéro.
void oublierHistoriques();
// Nœuds cumulés (fil principal) à la fin de l'itération « profondeur » de la dernière recherche,
// 0 si elle n'a pas été terminée.
uint64_t noeudsIteration(int profondeur);
int nombreFils();

void initTranspositionTable(size_t sizeMB);
void requestStop();

// Drapeau d'arret propre a l'appelant, consulte en plus de requestStop() par TOUTES les
// recherches qui suivent (nullptr pour n'en plus consulter aucun).
//
// Pourquoi en plus de requestStop() : searchBestMove() remet son propre drapeau a zero en
// demarrant. Un arret demande juste avant que la recherche ne commence — l'interface lance le
// fil, puis l'utilisateur joue aussitot — etait donc efface, et l'appelant attendait la fin
// du budget de temps (jusqu'a une minute pour l'analyse continue). Ce drapeau-ci appartient a
// l'appelant, qui l'arme AVANT de lancer le fil : rien ne peut l'effacer.
// A appeler depuis le fil qui lance la recherche, avant searchBestMove().
void definirDrapeauArret(const std::atomic<bool>* drapeau);

// Expose la logique de detection de repetition pour les tests unitaires directs
bool debugIsRepetitionDraw(const Board& b, const std::vector<uint64_t>& history);

// Recherche à profondeur progressive, bornée en temps (millisecondes). S'arrête et garde le
// dernier résultat complet si le budget est dépassé avant la fin d'une profondeur, ou si
// requestStop() a été appelé depuis un autre thread (commande UCI "stop").
// gameHistory : hachages des positions réellement survenues dans la partie jusqu'ici (position
// courante incluse), nécessaire pour détecter la nulle par triple répétition.
//
// tempsSoupleMs (facultatif, 0 = désactivé) : limite « souple », vérifiée à la fin de chaque
// profondeur. Elle est ajustée par la stabilité du meilleur coup (coup stable : on s'arrête plus
// tôt ; coup qui change : on prolonge) et par l'évolution du score (score qui chute : on
// prolonge). timeLimitMs reste la limite dure, jamais dépassée.
SearchResult searchBestMove(Board& b, int maxDepth, int timeLimitMs,
                            const std::vector<uint64_t>& gameHistory = {},
                            const RapporteurRecherche& rapporteur = nullptr,
                            int tempsSoupleMs = 0);

// Coup racine avec son score EXACT.
struct ScoredMove { Move move; int score; };

// Evalue TOUS les coups possibles et les retourne tries du meilleur au moins bon.
//
// Pourquoi une fonction separee ? searchBestMove() utilise l'elagage alpha-beta, qui ne garantit
// des scores exacts que pour le meilleur coup : les autres ne recoivent qu'une BORNE ("au moins
// aussi mauvais que X"). Les classer serait donc trompeur. Ici chaque coup racine est cherche
// avec une fenetre complete, ce qui coute plus cher mais donne un vrai classement.
//
// Sert a regler la force de jeu : choisir deliberement le N-ieme meilleur coup produit un
// adversaire qui joue moins bien mais reste COHERENT, contrairement a un coup aleatoire qui
// donne une piece sans raison apres cinq coups corrects.
// depthReached et nodes (optionnels) recoivent la profondeur complete atteinte et le nombre
// de nœuds explores, pour que l'appelant puisse les afficher comme apres une recherche normale.
std::vector<ScoredMove> searchAllRootMoves(Board& b, int maxDepth, int timeLimitMs,
                                           const std::vector<uint64_t>& gameHistory = {},
                                           int* depthReached = nullptr,
                                           uint64_t* nodes = nullptr);
