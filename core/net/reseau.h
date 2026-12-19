// SPDX-License-Identifier: GPL-3.0-or-later
// reseau.h — Fil reseau du jeu en ligne, partage par les clients de bureau.
//
// Deplace de windows/src/ vers core/net/ le jour ou la version Qt est arrivee : la boucle de
// sondage, sa cadence adaptative et la discipline d'instantane n'ont rien de specifique a
// Windows. Seul le TRANSPORT l'etait, et il est desormais injecte — WinHTTP d'un cote, Qt de
// l'autre. Dupliquer cette boucle aurait condamne les deux copies a diverger.
//
// POURQUOI UN THREAD DEDIE, ET UN SEUL
// Chaque action du protocole est un aller-retour HTTP : quelques dizaines de millisecondes en
// local, plusieurs secondes sur un reseau capricieux. Sur le fil d'interface, la fenetre se
// figerait a chaque sondage. Un thread unique suffit, et il presente un second avantage :
// online::Client n'est touche que par lui, donc aucun verrou n'est necessaire a l'interieur
// du protocole.
//
// L'interface, elle, ne lit jamais le client : elle lit un INSTANTANE recopie sous verrou
// apres chaque operation. C'est la meme discipline que la version Android impose a Kotlin,
// et pour la meme raison.
#pragma once
#include "online.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// Copie figee de l'etat du reseau, destinee a l'affichage.
struct InstantaneReseau {
    online::Phase phase = online::Phase::Deconnecte;
    std::string   pseudo;
    std::string   message;          // derniere erreur, ou vide
    std::vector<online::JoueurEnLigne> joueurs;
    int           idDefiRecu = 0;
    std::string   defiDe;
    // Partie en cours
    int           idPartie = 0;
    bool          partieValide = false;
    bool          jeSuisBlanc = true;
    bool          aMonTour = false;
    bool          nulleReclamable = false;
    std::string   adversaire;
    std::string   fen;
    online::Issue issue = online::Issue::Aucune;
    std::string   raisonNulle;      // « repetition », « fifty_moves »… quand issue == Nulle
};

class Reseau {
public:
    // 'notifier' est appele depuis le FIL RESEAU chaque fois que l'instantane change.
    // L'implementation doit se contenter de reveiller l'interface — PostMessage sous Windows,
    // un signal en file d'attente sous Qt : tout traitement reel appartient au fil graphique.
    // 'transport' doit vivre plus longtemps que le Reseau : il est utilise par le fil.
    Reseau(online::Transport& transport, std::string url, std::function<void()> notifier);
    ~Reseau();

    void demarrer();
    void arreter();

    // Commandes. Toutes rendent la main immediatement : le travail part sur le thread.
    void seConnecter(const std::string& pseudo);
    void defier(const std::string& tokenCible);
    void annulerDefi();
    void repondreAuDefi(int idDefi, bool accepter);
    void jouerCoup(const Move& coup);
    void reclamerNulle();
    void quitterLaPartie();
    void seDeconnecter();

    InstantaneReseau instantane() const;

private:
    void boucle();
    void empiler(std::function<void(online::Client&)> commande);
    void publier();                 // recopie l'etat du client dans l'instantane

    online::Client   m_client;
    std::function<void()> m_notifier;

    std::thread              m_thread;
    std::atomic<bool>        m_stop{false};
    mutable std::mutex       m_mutex;
    std::condition_variable  m_reveil;
    std::deque<std::function<void(online::Client&)>> m_commandes;
    InstantaneReseau         m_instantane;
};
