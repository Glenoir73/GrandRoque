// SPDX-License-Identifier: GPL-3.0-or-later
// main.cpp — Bot de jeu en ligne : un client comme les autres, sans interface.
//
// POURQUOI UN CLIENT ET NON UN BOT DANS api.php
// api.php est l'ARBITRE de toutes les parties, humaines comprises. Y greffer un moteur de jeu
// ferait courir a chaque partie humaine le risque d'un defaut introduit pour les bots. Et le
// moteur C++ n'est de toute facon pas appelable depuis PHP : un bot cote serveur jouerait avec
// une recherche ecrite en PHP, sans rapport avec les ~2600 Elo du vrai moteur.
//
// Ici, le bot s'enregistre, sonde, accepte les defis et joue. Le serveur ne sait meme pas
// qu'il n'est pas humain, et aucune ligne d'api.php ne change.
//
// CE QUE LE BOT NE FAIT PAS
// Il ne defie personne : il attend d'etre defie. Deux consequences voulues — un bot ne peut
// pas en defier un autre, et un joueur humain n'est jamais sollicite.
#include "http_bot.h"
#include "../core/game/game.h"
#include "../core/game/langue.h"
#include "../core/net/online.h"

#include <chrono>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <thread>

namespace {

volatile std::sig_atomic_t g_arret = 0;
void surSignal(int) { g_arret = 1; }

void journal(const char* format, ...) {
    char horodatage[32];
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    std::strftime(horodatage, sizeof(horodatage), "%Y-%m-%d %H:%M:%S", &tm);

    char ligne[1024];
    va_list args;
    va_start(args, format);
    vsnprintf(ligne, sizeof(ligne), format, args);
    va_end(args);

    // systemd lit la sortie standard et l'horodate lui-meme, mais le journal reste lisible
    // quand on lance le bot a la main pour le mettre au point.
    std::printf("%s  %s\n", horodatage, ligne);
    std::fflush(stdout);        // sans cela, rien n'apparait dans le journal avant la sortie
}

void dormir(int ms) {
    // Decoupe l'attente pour qu'un SIGTERM soit pris en compte sans attendre la fin du delai.
    const int pas = 200;
    for (int reste = ms; reste > 0 && !g_arret; reste -= pas)
        std::this_thread::sleep_for(std::chrono::milliseconds(reste < pas ? reste : pas));
}

struct Options {
    std::string url     = "http://127.0.0.1/echecs/api.php";
    std::string hote;                    // en-tete Host force ; vide = deduit de l'URL
    std::string pseudo  = "Bot";
    Level       niveau  = Level::Moyen;
    int         sondageLobbyMs = 5000;   // < ONLINE_THRESHOLD (15 s) cote serveur
    int         sondagePartieMs = 1000;  // en attente du coup adverse
    int         reflexionMinMs = 800;    // plancher : un coup instantane deroute l'adversaire
    int         delaiHttpMs = 10000;
};

bool lireNiveau(const char* texte, Level& sortie) {
    const struct { const char* nom; Level valeur; } noms[] = {
        { "debutant", Level::Debutant }, { "facile", Level::Facile },
        { "moyen",    Level::Moyen },    { "avance", Level::Avance },
    };
    for (auto& n : noms) if (std::strcmp(texte, n.nom) == 0) { sortie = n.valeur; return true; }
    return false;
}

void usage(const char* programme) {
    std::printf(
        "Usage : %s [options]\n"
        "  --url <adresse>      adresse d'api.php en clair      (defaut : http://127.0.0.1/echecs/api.php)\n"
        "  --hote <nom>         en-tete Host force : designe le vhost quand on vise 127.0.0.1\n"
        "  --pseudo <nom>       nom affiche dans le lobby        (defaut : Bot)\n"
        "  --niveau <n>         debutant | facile | moyen | avance  (defaut : moyen)\n"
        "  --sondage-lobby <ms> cadence au repos                 (defaut : 5000, maximum utile 15000)\n"
        "  --sondage-partie <ms> cadence en attente du coup adverse (defaut : 1000)\n"
        "  --reflexion-min <ms> duree minimale avant de repondre (defaut : 800)\n"
        "  --delai-http <ms>    delai de garde du transport      (defaut : 10000)\n",
        programme);
}

bool lireOptions(int argc, char** argv, Options& o) {
    for (int i = 1; i < argc; i++) {
        auto suivant = [&](const char*& ou) {
            if (i + 1 >= argc) return false;
            ou = argv[++i];
            return true;
        };
        const char* valeur = nullptr;
        if (!std::strcmp(argv[i], "--url")            && suivant(valeur)) o.url = valeur;
        else if (!std::strcmp(argv[i], "--hote")      && suivant(valeur)) o.hote = valeur;
        else if (!std::strcmp(argv[i], "--pseudo")    && suivant(valeur)) o.pseudo = valeur;
        else if (!std::strcmp(argv[i], "--niveau")    && suivant(valeur)) {
            if (!lireNiveau(valeur, o.niveau)) { std::printf("niveau inconnu : %s\n", valeur); return false; }
        }
        else if (!std::strcmp(argv[i], "--sondage-lobby")  && suivant(valeur)) o.sondageLobbyMs = std::atoi(valeur);
        else if (!std::strcmp(argv[i], "--sondage-partie") && suivant(valeur)) o.sondagePartieMs = std::atoi(valeur);
        else if (!std::strcmp(argv[i], "--reflexion-min")  && suivant(valeur)) o.reflexionMinMs = std::atoi(valeur);
        else if (!std::strcmp(argv[i], "--delai-http")     && suivant(valeur)) o.delaiHttpMs = std::atoi(valeur);
        else { usage(argv[0]); return false; }
    }
    // Le serveur ne liste dans le lobby que les sessions vues depuis moins de 15 secondes :
    // sonder plus lentement rendrait le bot invisible la moitie du temps.
    if (o.sondageLobbyMs > 12000) o.sondageLobbyMs = 12000;
    if (o.sondageLobbyMs < 500)   o.sondageLobbyMs = 500;
    if (o.sondagePartieMs < 250)  o.sondagePartieMs = 250;
    return true;
}

// Joue le coup du moteur dans la position transmise par le serveur. Rend false si le serveur
// refuse, ce qui ne devrait pas arriver mais ne doit pas faire boucler le bot a vide.
bool jouerSonTour(online::Client& client, const Options& o) {
    Board plateau;
    if (!plateau.loadFEN(client.partie().fen)) {
        journal("position illisible, on attend le prochain etat");
        return false;
    }

    // L'historique de hachage n'est pas transmis par le serveur. Il ne sert qu'a la detection
    // de repetition, dont le serveur se charge lui-meme : le passer vide est sans consequence
    // sur la qualite du coup.
    int profondeur = 0, score = 0;
    uint64_t noeuds = 0;
    auto debut = std::chrono::steady_clock::now();
    Move coup = choisirCoupMoteur(plateau, {}, o.niveau, &profondeur, &noeuds, &score);
    auto ecoule = std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now() - debut).count();

    std::vector<Move> legaux;
    generateLegalMoves(plateau, legaux);
    std::string notation = notationCoup(plateau, legaux, coup);

    if (ecoule < o.reflexionMinMs) dormir((int)(o.reflexionMinMs - ecoule));
    if (g_arret) return false;

    if (!client.jouerCoup(coup)) {
        journal("le serveur refuse %s : %s", notation.c_str(), client.derniereErreur().c_str());
        return false;
    }
    journal("joue %s  (prof %d, %llu noeuds, score %d, %lld ms)", notation.c_str(),
            profondeur, (unsigned long long)noeuds, score, (long long)ecoule);
    return true;
}

} // namespace

int main(int argc, char** argv) {
    Options o;
    if (!lireOptions(argc, argv, o)) return 2;

    std::signal(SIGINT,  surSignal);
    std::signal(SIGTERM, surSignal);
    std::signal(SIGPIPE, SIG_IGN);      // une connexion coupee doit rendre une erreur, pas tuer

    Game::initEngineOnce();
    definirNombreFils(1);               // le serveur peut faire tourner plusieurs bots : un cœur chacun
    definirLangue(Langue::FR);          // la notation du journal, rien de plus

    bot::TransportLocal transport(o.delaiHttpMs, o.hote);
    online::Client client(transport, o.url);

    journal("demarrage : pseudo « %s », niveau %s, serveur %s%s%s",
            o.pseudo.c_str(), levelConfig(o.niveau).nom, o.url.c_str(),
            o.hote.empty() ? "" : " (Host: ", o.hote.empty() ? "" : (o.hote + ")").c_str());

    int echecsConsecutifs = 0;
    int idPartieSuivie = 0;

    while (!g_arret) {
        // --- Enregistrement, et reenregistrement apres expiration ---
        if (client.phase() == online::Phase::Deconnecte) {
            if (!client.seConnecter(o.pseudo)) {
                journal("enregistrement impossible (%s), nouvelle tentative dans 10 s",
                        client.derniereErreur().c_str());
                dormir(10000);
                continue;
            }
            journal("enregistre sous « %s »", client.pseudo().c_str());
            echecsConsecutifs = 0;
        }

        if (!client.sonder()) {
            // 'not_registered' : la session a ete nettoyee cote serveur, typiquement apres
            // une coupure reseau de plus de deux minutes. Repartir de zero est la seule
            // issue — et il ne faut surtout pas marteler le serveur en attendant.
            std::string erreur = client.derniereErreur();
            if (erreur.find("not_registered") != std::string::npos) {
                journal("session expiree, reenregistrement");
                client.seDeconnecter();
                continue;
            }
            if (++echecsConsecutifs == 1 || echecsConsecutifs % 30 == 0)
                journal("sondage en echec (%s) — tentative %d", erreur.c_str(), echecsConsecutifs);
            dormir(echecsConsecutifs < 10 ? 2000 : 15000);   // recul progressif
            continue;
        }
        echecsConsecutifs = 0;

        switch (client.phase()) {

            case online::Phase::Lobby: {
                // Accepter le defi le plus recent, refuser les autres : les laisser en attente
                // ferait patienter des joueurs pour rien jusqu'a l'expiration du defi.
                const std::vector<online::DefiRecu>& defis = client.defis();
                for (size_t i = 0; i < defis.size() && !g_arret; i++) {
                    bool accepte = (i == 0);
                    if (client.repondreAuDefi(defis[i].id, accepte))
                        journal("%s le defi de « %s »", accepte ? "accepte" : "refuse",
                                defis[i].depuisPseudo.c_str());
                    else
                        journal("reponse au defi de « %s » impossible : %s",
                                defis[i].depuisPseudo.c_str(), client.derniereErreur().c_str());
                }
                if (defis.empty()) dormir(o.sondageLobbyMs);
                break;
            }

            case online::Phase::EnPartie: {
                // Rafraichir AVANT de rien annoncer : juste apres l'acceptation du defi,
                // partie() tient encore ses valeurs par defaut — le camp y est « Blancs » et
                // l'adversaire vide. Le journal annoncait donc le mauvais camp.
                if (!client.rafraichirPartie()) {
                    journal("etat de partie illisible : %s", client.derniereErreur().c_str());
                    dormir(o.sondagePartieMs);
                    break;
                }
                if (client.idPartie() != idPartieSuivie) {
                    idPartieSuivie = client.idPartie();
                    journal("partie %d engagee contre « %s », on joue les %s",
                            idPartieSuivie, client.partie().pseudoAdversaire.c_str(),
                            client.partie().jeSuisBlanc ? "Blancs" : "Noirs");
                }
                if (client.partie().aMonTour) {
                    if (!jouerSonTour(client, o)) dormir(o.sondagePartieMs);
                } else {
                    dormir(o.sondagePartieMs);
                }
                break;
            }

            case online::Phase::PartieFinie: {
                client.rafraichirPartie();
                const char* issue = "terminee";
                switch (client.partie().issue) {
                    case online::Issue::Nulle:      issue = "nulle"; break;
                    case online::Issue::Abandonnee: issue = "abandonnee par l'adversaire"; break;
                    case online::Issue::VictoireP1: issue = client.partie().jeSuisBlanc ? "gagnee" : "perdue"; break;
                    case online::Issue::VictoireP2: issue = client.partie().jeSuisBlanc ? "perdue" : "gagnee"; break;
                    default: break;
                }
                journal("partie %d %s — retour au lobby", idPartieSuivie, issue);
                // Sans cela, le bot resterait en phase « partie finie » et n'accepterait plus
                // aucun defi : le serveur l'a deja remis dans le lobby, il faut le suivre.
                client.quitterLaPartie();
                idPartieSuivie = 0;
                break;
            }

            default:
                dormir(o.sondageLobbyMs);
                break;
        }
    }

    // Sortie propre : liberer la session plutot que d'attendre son expiration. Sans cela, le
    // bot resterait affiche dans le lobby une quinzaine de secondes apres son arret, et une
    // partie en cours ne serait declaree abandonnee qu'au bout de deux minutes.
    journal("arret demande, liberation de la session");
    if (client.phase() == online::Phase::EnPartie) client.quitterLaPartie();
    client.seDeconnecter();
    return 0;
}
