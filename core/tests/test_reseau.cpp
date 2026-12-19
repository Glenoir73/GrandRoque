// SPDX-License-Identifier: GPL-3.0-or-later
// test_reseau.cpp — Le fil reseau, sans Windows, sans Qt, sans serveur.
//
// Ce test existe a cause du deplacement de reseau.{h,cpp} de windows/src/ vers core/net/.
// Avant, cette boucle n'etait compilee que par MSVC et ne s'executait que dans l'application
// Windows : une regression de concurrence ne se voyait qu'a l'usage. Depuis que le transport
// est injecte, un transport FACTICE suffit a la faire tourner avec g++ seul.
//
// Ce qui est verifie ici :
//   1. le fil demarre, prend les commandes et s'arrete proprement (pas d'interblocage) ;
//   2. le transport injecte est bien celui qui est appele ;
//   3. le notificateur est appele depuis le fil reseau a chaque changement d'instantane ;
//   4. l'instantane est lisible depuis le fil principal pendant que le fil reseau travaille.
//
// Ce qui n'est PAS verifie ici : le protocole lui-meme — c'est le role de run_online.sh,
// qui parle a un vrai api.php.
#include "../net/reseau.h"
#include "../engine/board.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

static int echecs = 0;

static void verifier(bool condition, const char* quoi) {
    std::printf("  %-4s %s\n", condition ? "ok" : "ECHEC", quoi);
    if (!condition) ++echecs;
}

// Transport factice : il ne parle a personne et repond toujours la meme chose. Il compte les
// appels et retient la derniere requete, ce qui suffit a prouver que c'est bien lui qui sert.
class TransportFactice : public online::Transport {
public:
    std::atomic<int> appels{0};
    std::string      derniereUrl;
    std::string      dernierCorps;
    std::mutex       mutex;

    online::Reponse poster(const std::string& url, const std::string& parametres) override {
        {
            std::lock_guard<std::mutex> v(mutex);
            derniereUrl  = url;
            dernierCorps = parametres;
        }
        ++appels;
        // Une reponse d'erreur applicative : la requete aboutit (ok = true, 200), mais le
        // serveur refuse. C'est le chemin qu'on veut voir traverse sans plantage, et celui
        // qui doit remplir le champ 'message' de l'instantane.
        online::Reponse r;
        r.ok       = true;
        r.codeHttp = 200;
        r.corps    = "{\"success\":false,\"error\":\"transport factice\"}";
        return r;
    }
};

int main() {
    std::printf("\n== FIL RESEAU PORTABLE ==\n");

    TransportFactice transport;
    std::atomic<int> reveils{0};
    std::atomic<bool> reveilDepuisUnAutreFil{false};
    const std::thread::id filPrincipal = std::this_thread::get_id();

    {
        Reseau reseau(transport, "https://exemple.invalide/api.php", [&] {
            ++reveils;
            // Le contrat de 'notifier' est d'etre appele DEPUIS le fil reseau : si cette
            // garantie tombait, PostMessage sous Windows et le signal en file d'attente sous
            // Qt deviendraient inutiles, et l'interface serait touchee depuis deux fils.
            if (std::this_thread::get_id() != filPrincipal) reveilDepuisUnAutreFil = true;
        });

        reseau.demarrer();

        // Une commande qui provoque un aller-retour.
        reseau.seConnecter("Testeur");

        // Lire l'instantane pendant que le fil travaille : sans verrou correct, ce sont les
        // outils de detection de course qui le diraient, mais un plantage ou une valeur
        // absurde se verrait deja ici.
        for (int i = 0; i < 200 && transport.appels == 0; ++i) {
            (void)reseau.instantane();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }

        // Des commandes supplementaires, dont une qui met un coup dans la file : c'est le
        // chemin le plus large de la boucle.
        reseau.jouerCoup(Move{});
        reseau.quitterLaPartie();
        reseau.seDeconnecter();

        for (int i = 0; i < 200 && transport.appels < 2; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));

        const InstantaneReseau inst = reseau.instantane();
        verifier(transport.appels > 0, "le transport injecte est appele");
        verifier(reveils > 0, "le notificateur est appele");
        verifier(reveilDepuisUnAutreFil, "le notificateur vient bien du fil reseau");
        verifier(!inst.message.empty(), "l'erreur du serveur remonte dans l'instantane");
        verifier(inst.phase == online::Phase::Deconnecte,
                 "une reponse en echec ne fait pas avancer la phase");

        std::printf("  (appels transport : %d, reveils : %d)\n",
                    transport.appels.load(), reveils.load());

        // La destruction, ici, doit joindre le fil sans interblocage. Si elle bloquait, le
        // test ne se terminerait pas — et c'est un resultat lisible : run.sh a un delai.
        reseau.arreter();
    }

    verifier(true, "destruction sans interblocage");

    std::printf("\n%s (%d echec(s))\n",
                echecs == 0 ? "FIL RESEAU PORTABLE : OK" : "FIL RESEAU PORTABLE : ECHEC",
                echecs);
    return echecs == 0 ? 0 : 1;
}
