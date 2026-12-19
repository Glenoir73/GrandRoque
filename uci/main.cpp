// SPDX-License-Identifier: GPL-3.0-or-later
// main.cpp — Adaptateur UCI : le moteur, parlant le protocole des interfaces d'echecs.
//
// A QUOI CELA SERT
// Le moteur est annonce a ~2600 Elo, et ce chiffre vient d'un tuning, pas d'un match. Branche
// sur Arena, Cute Chess ou Banksia, il joue contre d'autres moteurs et l'on obtient un Elo
// MESURE, avec sa barre d'erreur. Cela permet aussi de comparer deux versions du tuning entre
// elles, seul moyen honnete de savoir si un changement d'evaluation ameliore vraiment le jeu.
//
// CE FICHIER NE CONTIENT AUCUNE REGLE D'ECHECS
// Tout vient de core/ : la generation de coups, la recherche, la notation UCI, l'analyse d'un
// coup, le chargement et l'export FEN. Ce fichier ne fait que traduire des lignes de texte en
// appels, et des resultats en lignes de texte.
//
// DEUX CONTRAINTES DU PROTOCOLE
// 1. La recherche doit tourner sur un FIL SEPARE. UCI autorise « stop » pendant une recherche,
//    et « go infinite » ne s'arrete que comme cela : lire l'entree standard en meme temps est
//    donc obligatoire, pas un raffinement.
// 2. Exactement UN « bestmove » par « go », jamais zero, jamais deux. Une interface qui
//    n'en recoit pas attend indefiniment ; une qui en recoit deux se desynchronise pour le
//    reste de la partie. D'ou le drapeau m_rechercheEnCours et l'attente avant chaque go.
//
// Le moteur n'est PAS reentrant (son etat vit dans des variables globales de search.cpp) :
// un seul fil de recherche a la fois, toujours joint avant d'en lancer un autre.
#include "../core/engine/board.h"
#include "../core/engine/memoire.h"
#include "../core/engine/nnue.h"
#include "../core/engine/search.h"
#include "../core/engine/syzygy.h"
#include "../core/game/game.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

int bench(int profondeur);   // plus bas : commande « bench »

constexpr const char* NOM     = "GrandRoque";
constexpr const char* VERSION = "8.4";   // même numéro que la version web (ENGINE_VERSION de web/index.html)
constexpr const char* AUTEUR  = "Quidam Tools";

// Profondeur plafond. Le moteur borne sa recherche a MAX_PLY = 64 en interne ; 64 ici ne
// limite donc rien et sert seulement a donner une valeur finie a « go infinite ».
constexpr int PROFONDEUR_MAX = 64;

// Marge retenue sur le temps alloue, pour couvrir l'ecriture de la reponse et le trajet
// jusqu'a l'interface. Sans elle, un moteur qui consomme tout son budget perd a la pendule sur
// une partie serree — et c'est l'arbitre qui tranche, pas la qualite du jeu.
// Option UCI « Move Overhead » (nom habituel des moteurs), 30 ms par défaut.
constexpr int MARGE_MS_DEFAUT = 30;
// Table de transposition : jusqu'à 64 Go (listes multicœurs) ; si la mémoire manque, la table est
// réduite de moitié jusqu'à ce qu'elle tienne (initTranspositionTable).
constexpr int HASH_MAX_MO = 65536;

std::vector<std::string> mots(const std::string& ligne) {
    std::vector<std::string> sortie;
    std::istringstream flux(ligne);
    std::string mot;
    while (flux >> mot) sortie.push_back(mot);
    return sortie;
}

// Valeur entiere du jeton suivant 'cle', ou 'defaut' si la cle est absente.
long long entierApres(const std::vector<std::string>& jetons, const char* cle, long long defaut) {
    for (size_t i = 0; i + 1 < jetons.size(); i++)
        if (jetons[i] == cle) return std::strtoll(jetons[i + 1].c_str(), nullptr, 10);
    return defaut;
}

bool contient(const std::vector<std::string>& jetons, const char* mot) {
    for (const std::string& j : jetons) if (j == mot) return true;
    return false;
}

class MoteurUci {
public:
    // La position de depart DES LA CONSTRUCTION, et non a la premiere commande.
    //
    // Board n'a pas de constructeur qui la pose : « Board b; » laisse un echiquier indefini.
    // Sans cette initialisation, un « go » arrivant avant tout « position » valide — ce qui
    // arrive des qu'une FEN est refusee, ou qu'une interface envoie go sans position — lancait
    // la recherche sur de la memoire non initialisee. Le banc d'essai l'a trouve en envoyant
    // exprime des commandes malformees : segmentation fault.
    //
    // UCI ne dit pas explicitement quel est l'etat initial, mais la convention est la position
    // de depart, et c'est de toute facon la seule reponse sans danger.
    MoteurUci() {
        m_position.setStartPos();
        m_hachages.push_back(m_position.hashKey);
    }

    void boucle() {
        std::string ligne;
        while (std::getline(std::cin, ligne)) {
            // Un retour chariot traine quand l'interface est sous Windows et le moteur sous
            // Linux : le retirer, sinon « uci\r » n'est reconnu par aucune comparaison.
            while (!ligne.empty() && (ligne.back() == '\r' || ligne.back() == '\n')) ligne.pop_back();
            if (!traiter(ligne)) break;
        }
        // Fin de l'entree standard : l'interface a ferme le tuyau sans dire « quit ». Arreter
        // proprement de toute facon, sinon le processus survit a l'interface qui l'a lance.
        arreterEtJoindre();
    }

private:
    Board                 m_position;
    std::vector<uint64_t> m_hachages;     // positions reellement survenues, pour la repetition
    std::thread           m_fil;
    std::atomic<bool>     m_rechercheEnCours{false};
    int                   m_margeMs = MARGE_MS_DEFAUT;   // option Move Overhead
    bool                  m_chess960 = false;            // option UCI_Chess960
    int                   m_tailleTableMo = 64;

    void nouvellePartie() {
        arreterEtJoindre();
        initTranspositionTable((size_t)m_tailleTableMo);
        oublierHistoriques();
        m_position.setStartPos();
        m_hachages.clear();
        m_hachages.push_back(m_position.hashKey);
    }

    void arreterEtJoindre() {
        if (m_fil.joinable()) {
            requestStop();
            m_fil.join();
        }
    }

    bool traiter(const std::string& ligne) {
        const std::vector<std::string> j = mots(ligne);
        if (j.empty()) return true;                 // ligne vide : UCI demande de l'ignorer
        const std::string& cmd = j[0];

        if (cmd == "uci")        { identifier();            return true; }
        if (cmd == "isready")    { repondrePret();          return true; }
        if (cmd == "setoption")  { option(j);               return true; }
        if (cmd == "ucinewgame") { nouvellePartie();        return true; }
        if (cmd == "position")   { definirPosition(j);      return true; }
        if (cmd == "go")         { lancer(j);               return true; }
        if (cmd == "stop")       { requestStop();           return true; }
        if (cmd == "ponderhit")  { return true; }           // on ne reflechit jamais a l'avance
        if (cmd == "quit")       { return false; }

        // Commandes hors protocole, utiles au diagnostic.
        if (cmd == "bench") {
            arreterEtJoindre();
            const int fils = nombreFils();
            bench(j.size() >= 2 ? std::max(1, std::atoi(j[1].c_str())) : 13);
            definirNombreFils(fils);
            initTranspositionTable((size_t)m_tailleTableMo);
            return true;
        }
        if (cmd == "d" || cmd == "board") {
            std::printf("%s\n", m_position.toFEN().c_str());
            std::fflush(stdout);
            return true;
        }
        // UCI impose d'IGNORER ce qu'on ne comprend pas, sans rien repondre : une interface
        // envoie des commandes d'extensions qu'un moteur n'a pas a connaitre, et repondre une
        // erreur la ferait echouer.
        return true;
    }

    void identifier() {
        std::printf("id name %s %s\n", NOM, VERSION);
        std::printf("id author %s\n", AUTEUR);
        // Une seule option, et elle est reelle : la table de transposition. Declarer des
        // options qu'on ignore ensuite est pire que de n'en declarer aucune, car l'interface
        // croit les avoir reglees.
        std::printf("option name Hash type spin default 64 min 1 max %d\n", HASH_MAX_MO);
        std::printf("option name Move Overhead type spin default %d min 0 max 5000\n", MARGE_MS_DEFAUT);
        std::printf("option name UCI_Chess960 type check default false\n");
        std::printf("option name Threads type spin default 1 min 1 max 64\n");
        // Reseau NNUE : le reseau integre est charge au demarrage ; EvalFile en essaie un autre
        // (fichier quantised.bin de bullet), avec son echelle d'entrainement.
        std::printf("option name EvalFile type string default <aucun>\n");
        std::printf("option name SyzygyPath type string default <empty>\n");
        std::printf("option name SyzygyProbeLimit type spin default %d min 0 max 7\n", margesRecherche().tbLimite);
        std::printf("option name NnueScale type spin default %d min 50 max 2000\n", nnue::echelle());
        // Marges de la recherche : servent a les affiner par des matchs (nnue/tester.sh, nnue/spsa.py).
        {
            const MargesRecherche m = margesRecherche();
            // Paramètres numériques réglables (SPSA : nnue/spsa.py)
            int n = 0;
            const ParamReglable* t = parametresReglables(n);
            for (int i = 0; i < n; i++)
                std::printf("option name %s type spin default %d min %d max %d\n", t[i].nom, m.*(t[i].champ), t[i].min, t[i].max);
        }
#if defined(_WIN32)
        // Grandes pages Windows (droit « Verrouiller des pages en mémoire ») : réseau et table
        std::printf("info string large pages: %s\n", memoire::nbGrandesPages() ? "yes" : "no");
#endif
        std::printf("uciok\n");
        std::fflush(stdout);
    }

    void repondrePret() {
        // « isready » doit recevoir sa reponse MEME pendant une recherche : l'interface s'en
        // sert pour verifier que le moteur est vivant. Ne pas joindre le fil ici.
        std::printf("readyok\n");
        std::fflush(stdout);
    }

    void option(const std::vector<std::string>& j) {
        // Forme : setoption name <nom> value <valeur>. Le nom peut contenir des espaces, d'ou
        // la recherche des deux mots-cles plutot qu'un decoupage par position.
        size_t iNom = 0, iVal = 0;
        for (size_t i = 0; i < j.size(); i++) {
            if (j[i] == "name")  iNom = i + 1;
            if (j[i] == "value") iVal = i + 1;
        }
        if (!iNom || iNom >= j.size()) return;
        std::string nom;
        for (size_t i = iNom; i < j.size() && j[i] != "value"; i++) {
            if (!nom.empty()) nom += ' ';
            nom += j[i];
        }
        if (nom == "EvalFile" && iVal && iVal < j.size()) {
            std::string chemin;
            for (size_t i = iVal; i < j.size(); i++) { if (!chemin.empty()) chemin += ' '; chemin += j[i]; }
            arreterEtJoindre();
            if (chemin == "<aucun>" || chemin.empty()) return;
            if (nnue::charger(chemin)) std::printf("info string reseau NNUE charge : %s\n", chemin.c_str());
            else std::printf("info string echec du chargement du reseau NNUE : %s\n", chemin.c_str());
            std::fflush(stdout);
            return;
        }
        // Tables de finales Syzygy : un ou plusieurs dossiers (séparés par « : », ou « ; » sous
        // Windows) ; « <empty> » ou vide les désactive.
        if (nom == "SyzygyPath" && iVal) {
            std::string chemin;
            for (size_t i = iVal; i < j.size(); i++) { if (!chemin.empty()) chemin += ' '; chemin += j[i]; }
            arreterEtJoindre();
            const int n = syzygy::initialiser(chemin);
            if (n > 0) std::printf("info string tables Syzygy chargees : jusqu'a %d pieces\n", n);
            else if (!chemin.empty() && chemin != "<empty>")
                std::printf("info string aucune table Syzygy trouvee dans : %s\n", chemin.c_str());
            std::fflush(stdout);
            return;
        }
        if (nom == "SyzygyProbeLimit" && iVal && iVal < j.size()) {
            arreterEtJoindre();
            MargesRecherche m = margesRecherche();
            m.tbLimite = std::clamp((int)std::strtol(j[iVal].c_str(), nullptr, 10), 0, 7);
            definirMargesRecherche(m);
            return;
        }
        if (nom == "NnueScale" && iVal && iVal < j.size()) {
            arreterEtJoindre();
            nnue::definirEchelle((int)std::strtol(j[iVal].c_str(), nullptr, 10));
            return;
        }
        {
            int n = 0;
            const ParamReglable* t = parametresReglables(n);
            for (int i = 0; i < n; i++)
                if (nom == t[i].nom && iVal && iVal < j.size()) {
                    arreterEtJoindre();
                    MargesRecherche m = margesRecherche();
                    m.*(t[i].champ) = std::clamp((int)std::strtol(j[iVal].c_str(), nullptr, 10), t[i].min, t[i].max);
                    definirMargesRecherche(m);
                    return;
                }
        }
        if (nom == "Threads" && iVal && iVal < j.size()) {
            arreterEtJoindre();
            definirNombreFils((int)std::strtol(j[iVal].c_str(), nullptr, 10));
            return;
        }
        if (nom == "UCI_Chess960" && iVal && iVal < j.size()) {
            m_chess960 = (j[iVal] == "true");
            return;
        }
        if (nom == "Move Overhead" && iVal && iVal < j.size()) {
            m_margeMs = std::clamp((int)std::strtol(j[iVal].c_str(), nullptr, 10), 0, 5000);
            return;
        }
        if (nom == "Hash" && iVal && iVal < j.size()) {
            const long long mo = std::strtoll(j[iVal].c_str(), nullptr, 10);
            if (mo >= 1 && mo <= HASH_MAX_MO) {
                m_tailleTableMo = (int)mo;
                arreterEtJoindre();
                initTranspositionTable((size_t)m_tailleTableMo);
            }
        }
    }

    void definirPosition(const std::vector<std::string>& j) {
        arreterEtJoindre();

        size_t i = 1;
        Board depart;
        if (i < j.size() && j[i] == "startpos") {
            depart.setStartPos();
            i++;
        } else if (i < j.size() && j[i] == "fen") {
            // La FEN occupe les jetons suivants jusqu'a « moves » : elle en compte six, mais
            // les deux derniers sont optionnels et certaines interfaces les omettent. On
            // rassemble donc tout ce qui precede « moves » plutot que d'en compter six.
            std::string fen;
            for (i++; i < j.size() && j[i] != "moves"; i++) {
                if (!fen.empty()) fen += ' ';
                fen += j[i];
            }
            if (!depart.loadFEN(fen)) {
                // Une FEN refusee laisse la position INCHANGEE. Charger a moitie serait pire :
                // le moteur jouerait depuis une position que l'interface ne connait pas.
                std::fprintf(stderr, "info string FEN refusee, position inchangee : %s\n",
                             fen.c_str());
                return;
            }
        } else {
            return;
        }

        // Chess960 : roques notés « le roi prend sa tour » (e1h1) à l'entrée comme à la sortie.
        // Une FEN dont les tours de roque ne sont pas en a/h y passe d'elle-même (loadFEN).
        if (m_chess960) depart.chess960 = true;

        std::vector<uint64_t> hachages;
        hachages.push_back(depart.hashKey);

        if (i < j.size() && j[i] == "moves") {
            for (i++; i < j.size(); i++) {
                Move coup;
                if (!coupDepuisUCI(depart, j[i], coup)) {
                    std::fprintf(stderr, "info string coup illegal ignore : %s (position %s)\n",
                                 j[i].c_str(), depart.toFEN().c_str());
                    return;      // on ne garde pas une position a moitie rejouee
                }
                Undo u;
                depart.makeMove(coup, u);
                hachages.push_back(depart.hashKey);
            }
        }

        m_position = depart;
        m_hachages = hachages;
    }

    // Convertit les contraintes de temps d'UCI en un budget de reflexion, en millisecondes :
    // limite dure (jamais depassee) et limite souple (0 : aucune, toute la limite dure sert).
    struct Budget { int dur; int souple; };
    Budget budgetMs(const std::vector<std::string>& j) const {
        if (contient(j, "infinite")) return {1000 * 60 * 60, 0};   // une heure : « stop » tranchera

        const long long movetime = entierApres(j, "movetime", -1);
        if (movetime > 0) return {(int)std::max(1LL, movetime - m_margeMs), 0};

        const bool auxBlancs = (m_position.sideToMove == WHITE);
        const long long restant  = entierApres(j, auxBlancs ? "wtime" : "btime", -1);
        const long long increment = entierApres(j, auxBlancs ? "winc" : "binc", 0);
        // Ni pendule ni movetime : une profondeur demandee (« go depth N ») doit etre atteinte,
        // quel qu'en soit le temps ; sinon trois secondes par defaut.
        // De même pour un nombre de nœuds (« go nodes N »).
        if (restant <= 0)
            return {(entierApres(j, "depth", -1) > 0 || entierApres(j, "nodes", -1) > 0) ? 1000 * 60 * 60 : 3000, 0};
        const long long movestogo = entierApres(j, "movestogo", -1);

        // Une limite souple autour de restant / TempsCoups (plus les trois quarts de l'incrément),
        // ajustée par la recherche selon la stabilité du meilleur coup et la part de nœuds qu'il
        // prend, et une limite dure de TempsDur % de la souple, jamais plus du tiers de ce qui
        // reste (+73 ± 17 Elo contre l'ancienne répartition fixe, retirée depuis).
        const MargesRecherche mt = margesRecherche();
        const long long coups = movestogo > 0 ? std::max(1LL, movestogo) : mt.tempsCoups;
        long long souple = restant / coups + increment * mt.tempsInc / 100;
        long long dur = std::min(souple * mt.tempsDur / 100, restant / 3);
        souple = std::min(souple, dur);
        return {(int)std::max(1LL, dur - m_margeMs), (int)std::max(1LL, souple - m_margeMs)};
    }

    void lancer(const std::vector<std::string>& j) {
        // Un « go » pendant une recherche est une faute de l'interface, mais il ne doit pas
        // mettre deux fils dans le moteur : on attend la fin du precedent.
        arreterEtJoindre();

        const long long profondeurDemandee = entierApres(j, "depth", -1);
        const int profondeur = (profondeurDemandee > 0)
                                   ? (int)std::min(profondeurDemandee, (long long)PROFONDEUR_MAX)
                                   : PROFONDEUR_MAX;
        const Budget budget = budgetMs(j);
        const long long noeudsDemandes = entierApres(j, "nodes", -1);
        definirLimiteNoeuds(noeudsDemandes > 0 ? (uint64_t)noeudsDemandes : 0);

        Board position = m_position;                 // copie : le fil ne touche pas l'etat
        std::vector<uint64_t> hachages = m_hachages;

        m_rechercheEnCours = true;
        m_fil = std::thread([this, position, hachages, profondeur, budget]() mutable {
            const SearchResult r = searchBestMove(position, profondeur, budget.dur, hachages,
                                                  [](const InfoRecherche& info) {
                emettreInfo(info);
            }, budget.souple);

            // Un « bestmove » par « go », sans exception. Meme sans coup legal — position de
            // mat ou de pat, qu'une interface peut tres bien soumettre — il faut repondre, et
            // « 0000 » est la notation convenue pour « aucun coup ».
            const std::string coup = (r.bestMove.from >= 0) ? r.bestMove.toUCI() : std::string("0000");
            std::printf("bestmove %s\n", coup.c_str());
            std::fflush(stdout);
            m_rechercheEnCours = false;
        });
    }

    static void emettreInfo(const InfoRecherche& info) {
        // Les nœuds par seconde : l'interface les affiche, et c'est la mesure qui dit tout de
        // suite si quelque chose cloche dans une partie.
        // En dessous de la milliseconde, le temps mesure vaut zero et la vitesse n'a pas de
        // sens : annoncer « nps 0 » afficherait un zero trompeur dans l'interface. On omet
        // alors le champ, ce que le protocole autorise.
        const bool vitesseConnue = info.tempsMs > 0;
        const long long nps = vitesseConnue
                                  ? (long long)(info.noeuds * 1000ull / (unsigned)info.tempsMs)
                                  : 0;
        std::string score = info.estMat
                                ? "mate " + std::to_string(info.matEnCoups)
                                : "cp " + std::to_string(info.scoreCp);

        // Variante principale complète (tableau triangulaire de la recherche : la suite
        // réellement cherchée, pas une reconstitution par la table de transposition).
        std::string pv;
        for (const Move& m : info.variante) { if (!pv.empty()) pv += ' '; pv += m.toUCI(); }
        if (pv.empty()) pv = info.meilleurCoup.toUCI();
        const unsigned long long tb = (unsigned long long)tbHits();
        const std::string tbTexte = tb ? " tbhits " + std::to_string(tb) : "";
        if (vitesseConnue)
            std::printf("info depth %d score %s nodes %llu nps %lld%s time %d pv %s\n",
                        info.profondeur, score.c_str(),
                        (unsigned long long)info.noeuds, nps, tbTexte.c_str(), info.tempsMs,
                        pv.c_str());
        else
            std::printf("info depth %d score %s nodes %llu%s time %d pv %s\n",
                        info.profondeur, score.c_str(),
                        (unsigned long long)info.noeuds, tbTexte.c_str(), info.tempsMs,
                        pv.c_str());
        std::fflush(stdout);
    }
};

// « bench » : recherche à profondeur fixe sur des positions variées, sur un fil, table neuve.
// Le total de nœuds identifie la recherche (deux versions qui cherchent pareil donnent le même
// total) et les nœuds/s mesurent la vitesse de la machine et du code. Format de Stockfish et
// d'OpenBench : « Nodes searched » et « Nodes/second ».
int bench(int profondeur) {
    static const char* POSITIONS[] = {
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
        "r1bqkb1r/pppp1ppp/2n2n2/4p3/2B1P3/5N2/PPPP1PPP/RNBQK2R w KQkq - 4 4",
        "r2q1rk1/pp2bppp/2n1pn2/3p4/3P4/2NBPN2/PP3PPP/R2Q1RK1 w - - 0 10",
        "8/5pk1/6p1/3P4/2p5/2P3P1/5PK1/8 w - - 0 40",
        "1k1r1b1r/3q1p2/p2p4/PppB1p1p/4P3/1R1Q3P/1PP2PP1/5RK1 w - b6 0 1",
        "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10",
        "6k1/5ppp/8/8/8/8/5PPP/3R2K1 w - - 0 1",
        "r1b2rk1/2q1bppp/p2ppn2/1p6/3BPP2/2N2B2/PPPQ2PP/2KR3R w - - 0 13",
        "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
        "4rrk1/pp1n3p/3q2pQ/2p1pb2/2PP4/2P3N1/P2B2PP/4RRK1 b - - 7 19",
        "2r3k1/1q3ppp/p3p3/1p1bP3/3B4/P1Q5/1PP2PPP/3R2K1 w - - 0 25",
        "8/8/1p1k4/p1p5/P1P1K3/1P6/8/8 w - - 0 50",
    };
    definirNombreFils(1);
    remettreStatsTri();
    uint64_t noeuds = 0;
    std::vector<uint64_t> parIter(profondeur + 1, 0);   // nœuds cumulés par itération, toutes positions
    const auto debut = std::chrono::steady_clock::now();
    for (const char* fen : POSITIONS) {
        initTranspositionTable(16);
        oublierHistoriques();     // chaque position cherchée seule (option HistGarde)
        Board b;
        b.loadFEN(fen);
        const SearchResult r = searchBestMove(b, profondeur, 1000 * 60 * 60, {b.hashKey});
        noeuds += r.nodes;
        for (int d = 1; d <= profondeur; d++) parIter[d] += noeudsIteration(d);
    }
    const double ms = (double)std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::steady_clock::now() - debut).count();
    std::printf("Nodes searched  : %llu\nNodes/second    : %llu\nTotal time (ms) : %.0f\n",
                (unsigned long long)noeuds, (unsigned long long)(noeuds * 1000.0 / std::max(1.0, ms)), ms);
    const StatsTri st = statsTri();
    if (st.coupures)
        std::printf("Tri : coupures au 1er coup %.1f %%, rang moyen du coup qui coupe %.3f (%llu coupures)\n",
                    100.0 * st.premier / st.coupures, (double)st.rangs / st.coupures,
                    (unsigned long long)st.coupures);
    if (st.calmes)
        std::printf("Tri des coups calmes : coupures au 1er calme %.1f %%, rang moyen parmi les calmes %.3f (%llu coupures)\n",
                    100.0 * st.calmesPremier / st.calmes, (double)st.calmesRangs / st.calmes,
                    (unsigned long long)st.calmes);
    // Facteur de branchement effectif : rapport des nœuds cumulés d'une itération à la précédente
    // (combien de fois plus de nœuds pour un demi-coup de plus). Plus il est bas, plus la recherche
    // élague efficacement. Moyenne géométrique sur les dernières itérations (les premières sont
    // dominées par les coûts fixes).
    if (profondeur >= 6 && parIter[profondeur] && parIter[profondeur - 5]) {
        std::printf("Branchement :");
        for (int d = profondeur - 4; d <= profondeur; d++)
            if (parIter[d - 1]) std::printf(" p%d %.2f", d, (double)parIter[d] / parIter[d - 1]);
        std::printf("  (moyenne p%d-p%d : %.2f)\n", profondeur - 4, profondeur,
                    std::pow((double)parIter[profondeur] / parIter[profondeur - 5], 1.0 / 5));
    }
    std::fflush(stdout);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    // Sortie sans tampon de ligne implicite : une interface lit la sortie du moteur au fil de
    // l'eau, et un tampon retiendrait « uciok » ou « bestmove » jusqu'a ce qu'il se remplisse.
    // L'interface attendrait alors une reponse deja ecrite. Chaque emission appelle fflush,
    // et ce reglage evite d'en dependre.
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::ios::sync_with_stdio(true);

    Game::initEngineOnce();
    definirNombreFils(1);      // convention UCI : un seul fil tant que l'option Threads ne dit pas autre chose

    // « GrandRoque bench [profondeur] » : mesure de vitesse et empreinte de la recherche
    // Options d'essai après la profondeur : « bench 13 NulVerif=0 Desactiver=2 »
    if (argc >= 2 && std::string(argv[1]) == "bench") {
        MargesRecherche m = margesRecherche();
        for (int i = 3; i < argc; i++) {
            const std::string a = argv[i];
            const size_t eg = a.find('=');
            if (eg == std::string::npos) continue;
            const std::string nom = a.substr(0, eg);
            const int v = std::atoi(a.c_str() + eg + 1);
            int n = 0;
            const ParamReglable* t = parametresReglables(n);
            bool trouve = false;
            for (int k = 0; k < n; k++) if (nom == t[k].nom) { m.*(t[k].champ) = std::clamp(v, t[k].min, t[k].max); trouve = true; }
            if (trouve) continue;
            if (nom == "EvalFile") {
                const std::string chemin = a.substr(eg + 1);
                if (!nnue::charger(chemin)) std::fprintf(stderr, "reseau illisible : %s\n", chemin.c_str());
            }
            else std::fprintf(stderr, "option inconnue pour bench : %s\n", nom.c_str());
        }
        definirMargesRecherche(m);
        return bench(argc >= 3 ? std::max(1, std::atoi(argv[2])) : 13);
    }

    MoteurUci moteur;
    moteur.boucle();
    return 0;
}
