// SPDX-License-Identifier: GPL-3.0-or-later
#include "online.h"
#include "json.h"
#include "trace.h"
#include <cstdio>

namespace online {

Client::Client(Transport& transport, std::string url)
    : m_transport(transport), m_url(std::move(url)) {}

std::string Client::requete(const std::string& action, const std::string& parametres) {
    std::string corps = "action=" + action;
    if (!parametres.empty()) corps += "&" + parametres;

    Reponse r = m_transport.poster(m_url, corps);
    if (!r.ok) {
        m_erreur = r.erreur.empty() ? "connexion impossible" : r.erreur;
        trace("client: %s -> TRANSPORT EN ECHEC : %s", action.c_str(), m_erreur.c_str());
        return "";
    }
    trace("client: %s -> recu %zu octets, http %d", action.c_str(), r.corps.size(), r.codeHttp);
    return r.corps;
}

// ===== Reconstruction d'une position FEN depuis le plateau du serveur =====
//
// Le serveur transmet son plateau sous forme de tableau 8x8 d'objets
// {type, owner, hasMoved}. Le moteur local, lui, sait charger une FEN. Cette conversion donne
// donc gratuitement au client en ligne tout ce que le moteur sait faire : coups legaux pour
// surligner les destinations, detection d'echec, orientation.
//
// Les droits de roque ne sont pas transmis explicitement : ils se deduisent des drapeaux
// hasMoved du roi et des tours, exactement comme le fait positionKey() cote PHP.
static std::string fenDepuisPlateauServeur(const json::Valeur& plateau,
                                           const json::Valeur& enPassant,
                                           const std::string& tourCourant) {
    static const char* LETTRES = "pnbrqk";
    (void)LETTRES;

    std::string fen;
    // Rangees FEN de la 8 a la 1, soit les rangees serveur 0 a 7 dans l'ordre.
    for (int r = 0; r < 8; r++) {
        int vides = 0;
        for (int c = 0; c < 8; c++) {
            const json::Valeur& p = plateau[(size_t)r][(size_t)c];
            if (p.estNul()) { vides++; continue; }
            if (vides) { fen += std::to_string(vides); vides = 0; }
            std::string type = p["type"].versChaine();
            bool blanc = p["owner"].versChaine() == "p1";
            char lettre = type.empty() ? 'p' : type[0];
            fen += blanc ? (char)(lettre - 'a' + 'A') : lettre;
        }
        if (vides) fen += std::to_string(vides);
        if (r < 7) fen += '/';
    }

    fen += (tourCourant == "p1") ? " w " : " b ";

    // Droits de roque : le roi doit etre sur sa case d'origine et ne pas avoir bouge, la tour
    // concernee aussi.
    std::string roques;
    auto piece = [&](int r, int c) { return plateau[(size_t)r][(size_t)c]; };
    auto intact = [&](int r, int c, const char* type, const char* proprio) {
        const json::Valeur& p = piece(r, c);
        return !p.estNul() && p["type"].versChaine() == type &&
               p["owner"].versChaine() == proprio && !p["hasMoved"].versBool();
    };
    if (intact(7, 4, "k", "p1")) {
        if (intact(7, 7, "r", "p1")) roques += 'K';
        if (intact(7, 0, "r", "p1")) roques += 'Q';
    }
    if (intact(0, 4, "k", "p2")) {
        if (intact(0, 7, "r", "p2")) roques += 'k';
        if (intact(0, 0, "r", "p2")) roques += 'q';
    }
    fen += roques.empty() ? "-" : roques;

    // Case de prise en passant : le serveur donne la case de CAPTURE, ce qu'attend aussi la FEN.
    fen += ' ';
    if (enPassant.estNul()) {
        fen += '-';
    } else {
        int sq = caseDepuisServeur(enPassant["r"].versEntier(), enPassant["c"].versEntier());
        fen += (char)('a' + (sq % 8));
        fen += (char)('1' + (sq / 8));
    }

    // game_state ne transmet pas le compteur de demi-coups : la regle des 50 coups est
    // appliquee par le serveur, le moteur local n'a pas a la connaitre. On met 0, et le
    // numero de coup n'a aucune incidence sur la generation des coups.
    fen += " 0 1";
    return fen;
}

// ===== Actions =====

bool Client::seConnecter(const std::string& pseudo) {
    std::string corps = requete("register", "pseudo=" + json::encoderUrl(pseudo));
    json::Valeur v = json::analyser(corps);
    if (v["token"].estNul()) {
        if (m_erreur.empty()) m_erreur = v["error"].versChaine("reponse inattendue");
        return false;
    }
    m_token = v["token"].versChaine();
    m_pseudo = v["pseudo"].versChaine(pseudo);
    m_phase = Phase::Lobby;
    m_erreur.clear();
    return true;
}

bool Client::sonder() {
    if (m_token.empty()) return false;
    std::string corps = requete("poll", "token=" + json::encoderUrl(m_token));
    json::Valeur v = json::analyser(corps);
    if (v.estNul() || v.contient("error")) {
        if (m_erreur.empty()) m_erreur = v["error"].versChaine("sondage impossible");
        trace("client: poll REFUSE  estNul=%d contient(error)=%d  %zu octets : [%s]",
              (int)v.estNul(), (int)v.contient("error"), corps.size(),
              corps.substr(0, 160).c_str());
        return false;
    }

    m_joueurs.clear();
    for (const json::Valeur& j : v["online_players"].tableau())
        m_joueurs.push_back({ j["token"].versChaine(), j["pseudo"].versChaine() });

    m_defis.clear();
    for (const json::Valeur& d : v["incoming_challenges"].tableau())
        m_defis.push_back({ d["id"].versEntier(), d["from_pseudo"].versChaine() });

    // Le serveur fait autorite sur la phase : c'est lui qui bascule les deux joueurs en
    // 'playing' quand un defi est accepte. Un client qui deciderait seul se desynchroniserait
    // des que l'adversaire abandonne ou que la session expire.
    std::string statut = v["status"].versChaine();
    if (statut == "playing") {
        m_idPartie = v["game_id"].versEntier();
        if (m_phase != Phase::EnPartie) m_phase = Phase::EnPartie;
    } else if (statut == "waiting") {
        m_phase = Phase::DefiEnvoye;
    } else {
        // 'lobby' : si on etait en partie, c'est qu'elle vient de se terminer cote serveur.
        if (m_phase == Phase::EnPartie) m_phase = Phase::PartieFinie;
        else if (m_phase != Phase::PartieFinie) m_phase = Phase::Lobby;
    }
    m_erreur.clear();
    return true;
}

bool Client::defier(const std::string& tokenCible) {
    std::string corps = requete("challenge",
        "token=" + json::encoderUrl(m_token) + "&target=" + json::encoderUrl(tokenCible));
    json::Valeur v = json::analyser(corps);
    if (v["challenge_id"].estNul()) {
        m_erreur = v["error"].versChaine("defi refuse par le serveur");
        return false;
    }
    m_idDefiEnvoye = v["challenge_id"].versEntier();
    m_phase = Phase::DefiEnvoye;
    return true;
}

bool Client::annulerDefi() {
    if (m_idDefiEnvoye == 0) return false;
    requete("cancel_challenge", "token=" + json::encoderUrl(m_token) +
            "&challenge_id=" + std::to_string(m_idDefiEnvoye));
    m_idDefiEnvoye = 0;
    m_phase = Phase::Lobby;
    return true;
}

bool Client::repondreAuDefi(int idDefi, bool accepter) {
    std::string corps = requete("respond_challenge",
        "token=" + json::encoderUrl(m_token) +
        "&challenge_id=" + std::to_string(idDefi) +
        "&response=" + (accepter ? "accept" : "decline"));
    json::Valeur v = json::analyser(corps);
    if (!v["ok"].versBool()) {
        m_erreur = v["error"].versChaine("reponse au defi refusee");
        return false;
    }
    if (accepter) {
        m_idPartie = v["game_id"].versEntier();
        m_phase = Phase::EnPartie;
    }
    return true;
}

bool Client::rafraichirPartie() {
    if (m_idPartie == 0) return false;
    std::string corps = requete("game_state",
        "token=" + json::encoderUrl(m_token) + "&game_id=" + std::to_string(m_idPartie));
    json::Valeur v = json::analyser(corps);
    if (v.estNul() || v.contient("error")) {
        m_erreur = v["error"].versChaine("etat de partie illisible");
        m_partie.valide = false;
        return false;
    }

    std::string statut = v["status"].versChaine();
    m_partie.valide = true;
    m_partie.jeSuisBlanc = v["my_side"].versChaine() == "white";
    m_partie.pseudoAdversaire = v["pseudo_opponent"].versChaine();
    m_partie.raisonNulle = v["draw_reason"].versChaine();
    m_partie.nulleReclamable = v["draw_claimable"].versBool();

    std::string monCamp = v["my_color"].versChaine();          // "p1" ou "p2"
    m_partie.aMonTour = (statut == "playing") && (v["current_turn"].versChaine() == monCamp);

    if      (statut == "p1_win")   m_partie.issue = Issue::VictoireP1;
    else if (statut == "p2_win")   m_partie.issue = Issue::VictoireP2;
    else if (statut == "draw")     m_partie.issue = Issue::Nulle;
    else if (statut == "abandoned")m_partie.issue = Issue::Abandonnee;
    else                           m_partie.issue = Issue::Aucune;

    m_partie.fen = fenDepuisPlateauServeur(v["board"], v["en_passant_target"],
                                           v["current_turn"].versChaine());

    if (m_partie.issue != Issue::Aucune && m_phase == Phase::EnPartie)
        m_phase = Phase::PartieFinie;
    return true;
}

bool Client::jouerCoup(const Move& coup) {
    if (m_idPartie == 0) return false;

    // Le serveur ne compare que depart, arrivee et promotion (movesMatch) : il retrouve
    // lui-meme roque et prise en passant. Inutile donc de lui transmettre nos drapeaux.
    char promo[32] = "";
    if (coup.promotion != NO_PIECE) {
        const char lettres[] = { 'p', 'n', 'b', 'r', 'q', 'k' };
        snprintf(promo, sizeof(promo), ",\"promotion\":\"%c\"", lettres[(int)coup.promotion]);
    }
    char mouvement[160];
    snprintf(mouvement, sizeof(mouvement),
             "{\"fromR\":%d,\"fromC\":%d,\"toR\":%d,\"toC\":%d%s}",
             rangeeServeur(coup.from), colonneServeur(coup.from),
             rangeeServeur(coup.to),   colonneServeur(coup.to), promo);

    std::string corps = requete("move",
        "token=" + json::encoderUrl(m_token) +
        "&game_id=" + std::to_string(m_idPartie) +
        "&move=" + json::encoderUrl(mouvement));
    json::Valeur v = json::analyser(corps);
    if (!v["ok"].versBool()) {
        m_erreur = v["error"].versChaine("coup refuse");
        return false;
    }
    return true;
}

bool Client::reclamerNulle() {
    if (m_idPartie == 0) return false;
    std::string corps = requete("claim_draw",
        "token=" + json::encoderUrl(m_token) + "&game_id=" + std::to_string(m_idPartie));
    json::Valeur v = json::analyser(corps);
    if (!v["ok"].versBool()) {
        m_erreur = v["error"].versChaine("nulle non reclamable");
        return false;
    }
    return true;
}

bool Client::quitterLaPartie() {
    if (m_idPartie != 0) {
        requete("leave_game", "token=" + json::encoderUrl(m_token) +
                "&game_id=" + std::to_string(m_idPartie));
    }
    m_idPartie = 0;
    m_partie = EtatPartie{};
    m_phase = Phase::Lobby;
    return true;
}

void Client::seDeconnecter() {
    if (!m_token.empty()) requete("leave", "token=" + json::encoderUrl(m_token));
    m_token.clear();
    m_idPartie = 0;
    m_idDefiEnvoye = 0;
    m_joueurs.clear();
    m_defis.clear();
    m_partie = EtatPartie{};
    m_phase = Phase::Deconnecte;
}

} // namespace online
