// SPDX-License-Identifier: GPL-3.0-or-later
// online.h — Client du protocole de jeu en ligne d'api.php.
//
// PORTABLE : aucun appel systeme ici. Le transport HTTP est une interface abstraite, que
// chaque plateforme implemente a sa facon — WinHTTP sous Windows, des sockets dans les tests,
// OkHttp ou libcurl le jour ou la version Android en aura besoin. La machine a etats, le
// format des requetes et la lecture des reponses sont ecrits une fois.
//
// A FAIRE AVANT TOUT : appeler Game::initEngineOnce(). Le client se sert du moteur local pour
// surligner les destinations possibles a partir de la FEN qu'il reconstruit, ce qui suppose les
// tables d'attaque et les bitboards magiques construits — meme si aucune recherche n'est
// jamais lancee en partie en ligne.
//
// LE SERVEUR EST L'ARBITRE. api.php embarque son propre moteur de regles : il valide chaque
// coup, detecte mat, pat, triple repetition et regle des 50 coups. Le client ne lui fait donc
// pas confiance a l'envers — il propose un coup, le serveur l'accepte ou le refuse. Le moteur
// local ne sert qu'a l'affichage : surligner les destinations possibles et le roi en echec.
#pragma once
#include "../engine/board.h"
#include <string>
#include <vector>

namespace online {

// ===== Transport HTTP =====

struct Reponse {
    bool        ok = false;       // la requete a abouti (le corps peut quand meme etre une erreur applicative)
    int         codeHttp = 0;
    std::string corps;
    std::string erreur;           // message de transport, si ok == false
};

// A implementer par plateforme. Une seule methode : api.php lit ses parametres dans $_REQUEST,
// donc GET et POST se valent ; on poste pour ne pas buter sur la longueur d'URL avec le JSON
// d'un coup.
class Transport {
public:
    virtual ~Transport() = default;
    // 'parametres' est deja encode en application/x-www-form-urlencoded.
    virtual Reponse poster(const std::string& url, const std::string& parametres) = 0;
};

// ===== Etats =====

enum class Phase {
    Deconnecte,     // pas encore enregistre
    Lobby,          // enregistre, en attente
    DefiEnvoye,     // on a defie quelqu'un, en attente de sa reponse
    EnPartie,       // une partie est en cours
    PartieFinie,    // la partie vient de se terminer, le resultat est lisible
};

struct JoueurEnLigne {
    std::string token;
    std::string pseudo;
};

struct DefiRecu {
    int         id = 0;
    std::string depuisPseudo;
};

// Resultat d'une partie, tel que le serveur le nomme.
enum class Issue { Aucune, VictoireP1, VictoireP2, Nulle, Abandonnee };

struct EtatPartie {
    bool        valide = false;
    bool        jeSuisBlanc = true;        // my_side
    bool        aMonTour = false;
    std::string pseudoAdversaire;
    Issue       issue = Issue::Aucune;
    std::string raisonNulle;
    bool        nulleReclamable = false;
    // Position reconstruite depuis le plateau du serveur, prete pour le moteur local.
    std::string fen;
};

// ===== Client =====

class Client {
public:
    // 'url' est l'adresse complete d'api.php, par exemple
    // "https://example.org/echecs/api.php".
    Client(Transport& transport, std::string url);

    // Toutes ces methodes sont BLOQUANTES (un aller-retour HTTP). A appeler depuis un thread
    // de travail, jamais depuis le fil d'interface.
    bool seConnecter(const std::string& pseudo);
    bool sonder();                                    // action=poll : rafraichit lobby et defis
    bool defier(const std::string& tokenCible);
    bool annulerDefi();
    bool repondreAuDefi(int idDefi, bool accepter);
    bool rafraichirPartie();                          // action=game_state
    bool jouerCoup(const Move& coup);                 // action=move
    bool reclamerNulle();
    bool quitterLaPartie();
    void seDeconnecter();

    Phase phase() const { return m_phase; }
    // Identifiant de la partie en cours, 0 si aucune. Sert a detecter un
    // CHANGEMENT de partie, pour ne pas afficher la position de la precedente.
    int   idPartie() const { return m_idPartie; }
    const std::string& pseudo() const { return m_pseudo; }
    const std::vector<JoueurEnLigne>& joueurs() const { return m_joueurs; }
    const std::vector<DefiRecu>& defis() const { return m_defis; }
    const EtatPartie& partie() const { return m_partie; }
    const std::string& derniereErreur() const { return m_erreur; }

private:
    std::string requete(const std::string& action, const std::string& parametres);

    Transport&  m_transport;
    std::string m_url;
    std::string m_token;
    std::string m_pseudo;
    Phase       m_phase = Phase::Deconnecte;
    int         m_idPartie = 0;
    int         m_idDefiEnvoye = 0;
    std::vector<JoueurEnLigne> m_joueurs;
    std::vector<DefiRecu>      m_defis;
    EtatPartie  m_partie;
    std::string m_erreur;
};

// ===== Conversions entre les deux representations du plateau =====
//
// Le serveur indexe board[rangee][colonne] avec rangee 0 en HAUT (cote p2) ; le moteur indexe
// les cases en LERF, a1 = 0. p1 est toujours les Blancs et occupe les rangees 6 et 7 du
// serveur, donc la rangee serveur r correspond a la rangee d'echecs 7 - r.

inline int caseDepuisServeur(int rangee, int colonne) { return (7 - rangee) * 8 + colonne; }
inline int rangeeServeur(int sq) { return 7 - (sq / 8); }
inline int colonneServeur(int sq) { return sq % 8; }

} // namespace online
