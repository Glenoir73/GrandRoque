// SPDX-License-Identifier: GPL-3.0-or-later
#include "reseau.h"
#include <chrono>

Reseau::Reseau(online::Transport& transport, std::string url,
               std::function<void()> notifier)
    : m_client(transport, std::move(url)), m_notifier(std::move(notifier)) {}

Reseau::~Reseau() { arreter(); }

void Reseau::demarrer() {
    if (m_thread.joinable()) return;
    m_stop = false;
    m_thread = std::thread([this] { boucle(); });
}

void Reseau::arreter() {
    if (!m_thread.joinable()) return;
    m_stop = true;
    m_reveil.notify_all();
    m_thread.join();
}

void Reseau::empiler(std::function<void(online::Client&)> commande) {
    {
        std::lock_guard<std::mutex> v(m_mutex);
        m_commandes.push_back(std::move(commande));
    }
    m_reveil.notify_one();      // ne pas attendre la fin du delai de sondage
}

// ===== Commandes =====

void Reseau::seConnecter(const std::string& pseudo) {
    empiler([pseudo](online::Client& c) { c.seConnecter(pseudo); });
}
void Reseau::defier(const std::string& tokenCible) {
    empiler([tokenCible](online::Client& c) { c.defier(tokenCible); });
}
void Reseau::annulerDefi() {
    empiler([](online::Client& c) { c.annulerDefi(); });
}
void Reseau::repondreAuDefi(int idDefi, bool accepter) {
    empiler([idDefi, accepter](online::Client& c) {
        if (c.repondreAuDefi(idDefi, accepter) && accepter) c.rafraichirPartie();
    });
}
void Reseau::jouerCoup(const Move& coup) {
    // Rafraichir juste apres l'envoi : le serveur a deja applique le coup, et on veut que le
    // damier le montre sans attendre le prochain sondage.
    empiler([coup](online::Client& c) { if (c.jouerCoup(coup)) c.rafraichirPartie(); });
}
void Reseau::reclamerNulle() {
    empiler([](online::Client& c) { if (c.reclamerNulle()) c.rafraichirPartie(); });
}
void Reseau::quitterLaPartie() {
    empiler([](online::Client& c) { c.quitterLaPartie(); });
}
void Reseau::seDeconnecter() {
    empiler([](online::Client& c) { c.seDeconnecter(); });
}

// ===== Boucle =====

void Reseau::publier() {
    InstantaneReseau i;
    i.phase = m_client.phase();
    i.pseudo = m_client.pseudo();
    i.message = m_client.derniereErreur();
    i.joueurs = m_client.joueurs();
    if (!m_client.defis().empty()) {
        i.idDefiRecu = m_client.defis().front().id;
        i.defiDe = m_client.defis().front().depuisPseudo;
    }
    i.idPartie = m_client.idPartie();
    const online::EtatPartie& p = m_client.partie();
    i.partieValide = p.valide;
    i.jeSuisBlanc = p.jeSuisBlanc;
    i.aMonTour = p.aMonTour;
    i.nulleReclamable = p.nulleReclamable;
    i.adversaire = p.pseudoAdversaire;
    i.fen = p.fen;
    i.issue = p.issue;
    i.raisonNulle = p.raisonNulle;

    {
        std::lock_guard<std::mutex> v(m_mutex);
        m_instantane = std::move(i);
    }
    if (m_notifier) m_notifier();
}

InstantaneReseau Reseau::instantane() const {
    std::lock_guard<std::mutex> v(m_mutex);
    return m_instantane;
}

void Reseau::boucle() {
    using namespace std::chrono;

    while (!m_stop) {
        // 1. Executer les commandes en attente
        for (;;) {
            std::function<void(online::Client&)> commande;
            {
                std::lock_guard<std::mutex> v(m_mutex);
                if (m_commandes.empty()) break;
                commande = std::move(m_commandes.front());
                m_commandes.pop_front();
            }
            commande(m_client);
            publier();
            if (m_stop) return;
        }

        // 2. Sondage periodique, selon la phase
        online::Phase phase = m_client.phase();
        int delaiMs = 2000;
        if (phase == online::Phase::Lobby || phase == online::Phase::DefiEnvoye) {
            m_client.sonder();
            publier();
            delaiMs = 2000;
        } else if (phase == online::Phase::EnPartie) {
            m_client.rafraichirPartie();
            // Sondage ADAPTATIF : inutile d'interroger le serveur toutes les secondes quand
            // c'est a nous de jouer — rien ne peut changer sauf un abandon. On accelere
            // seulement quand on attend le coup de l'adversaire, ou il faut etre reactif.
            delaiMs = m_client.partie().aMonTour ? 3000 : 1000;
            // Le sondage du lobby sert aussi de signe de vie : sans lui, le serveur declare
            // la session expiree au bout de deux minutes et abandonne la partie.
            m_client.sonder();
            publier();
        } else if (phase == online::Phase::PartieFinie) {
            m_client.sonder();
            publier();
            delaiMs = 3000;
        } else {
            delaiMs = 500;          // deconnecte : on attend surtout une commande
        }

        std::unique_lock<std::mutex> v(m_mutex);
        m_reveil.wait_for(v, milliseconds(delaiMs),
                          [this] { return m_stop || !m_commandes.empty(); });
    }
}
