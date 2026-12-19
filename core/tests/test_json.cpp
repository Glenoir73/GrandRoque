// SPDX-License-Identifier: GPL-3.0-or-later
// test_json.cpp — L'analyseur JSON, et en particulier les NOMBRES sous une locale a virgule.
//
// POURQUOI CE TEST EXISTE
// L'analyseur lisait les nombres avec std::strtod, qui depend de LC_NUMERIC. En francais, le
// separateur decimal est la virgule : sur « "game_id":62, » la glibc lit 62, prend la virgule
// pour un separateur decimal et la CONSOMME sans revenir en arriere. L'analyseur reprenait
// apres la virgule, trouvait un guillemet la ou il attendait une virgule, et rejetait l'objet
// ENTIER — en rendant une valeur nulle, indiscernable d'une panne serveur.
//
// Un programme C++ demarre en locale « C » et n'etait donc pas touche. Mais Qt appelle
// setlocale(LC_ALL, "") en construisant QApplication. Le defaut ne se voyait donc que dans la
// version Linux, sur un systeme francophone, et seulement sur les reponses portant un nombre
// suivi d'une virgule : un defi accepte laissait le joueur bloque sur le lobby, parce que
// « game_id » valant null passait et « game_id » valant 62 cassait tout.
//
// La lecon tient en une ligne : tout banc d'essai de ce fichier doit tourner SOUS LES DEUX
// LOCALES. C'est ce que fait run.sh, en generant fr_FR.UTF-8 si la machine ne l'a pas.
#include "../net/json.h"

#include <clocale>
#include <cstdio>
#include <cstring>
#include <string>

static int echecs = 0;

static void verifier(bool condition, const char* quoi) {
    std::printf("  %-4s %s\n", condition ? "ok" : "ECHEC", quoi);
    if (!condition) ++echecs;
}

// Les corps EXACTS releves dans la trace du client, ceux qui cassaient et ceux qui passaient.
static const char* CORPS_PLAYING =
    R"({"status":"playing","game_id":62,"online_players":[{"token":"8ee27ff219663858916cb31a170cf8d2","pseudo":"Ordinateur avancé"},{"token":"286940ccd327bbc48f105b7ba84dc8d7","pseudo":"Ordinateur débutant"},{"token":"db87ff6282125b1dbcec7447dcee414b","pseudo":"Ordinateur moyen"}],"incoming_challenges":[]})";

static const char* CORPS_LOBBY =
    R"({"status":"lobby","game_id":null,"online_players":[{"token":"8ee27ff219663858916cb31a170cf8d2","pseudo":"Ordinateur avancé"}],"incoming_challenges":[]})";

static void serie(const char* nomLocale) {
    std::printf("\n-- locale : %s --\n", nomLocale);

    // LE CAS QUI CASSAIT : un nombre suivi d'une virgule.
    {
        json::Valeur v = json::analyser(CORPS_PLAYING);
        verifier(!v.estNul(), "le corps « playing » s'analyse");
        verifier(v["status"].versChaine() == "playing", "status = playing");
        verifier(v["game_id"].versEntier() == 62, "game_id = 62 (nombre suivi d'une virgule)");
        verifier(v["online_players"].tableau().size() == 3, "trois joueurs");
        // L'accent echappe par PHP doit revenir en UTF-8.
        const std::string premier = v["online_players"][0]["pseudo"].versChaine();
        verifier(premier == "Ordinateur avanc\xC3\xA9", "l'accent \\u00e9 devient de l'UTF-8");
    }

    {
        json::Valeur v = json::analyser(CORPS_LOBBY);
        verifier(!v.estNul() && v["status"].versChaine() == "lobby", "le corps « lobby » s'analyse");
        verifier(v["game_id"].estNul(), "game_id vaut null");
    }

    // Les nombres, un par un. C'est la partie que la locale touchait.
    struct Cas { const char* json; double attendu; };
    const Cas cas[] = {
        {R"({"a":62,"b":1})",        62},
        {R"({"a":0,"b":1})",          0},
        {R"({"a":-7,"b":1})",        -7},
        {R"({"b":1,"a":62})",        62},   // nombre en FIN d'objet : l'ancien code passait ici
        {R"({"a":1.5,"b":1})",      1.5},
        {R"({"a":-0.25,"b":1})",  -0.25},
        {R"({"a":1e3,"b":1})",     1000},
        {R"({"a":1E3,"b":1})",     1000},
        {R"({"a":1e+3,"b":1})",    1000},
        {R"({"a":2500e-2,"b":1})",   25},
        {R"({"a":12345678901,"b":1})", 12345678901.0},
    };
    for (const Cas& c : cas) {
        json::Valeur v = json::analyser(c.json);
        const double obtenu = v["a"].versNombre(-999);
        const bool ok = !v.estNul() && obtenu == c.attendu && v["b"].versEntier() == 1;
        std::printf("  %-4s %s\n", ok ? "ok" : "ECHEC", c.json);
        if (!ok) {
            std::printf("       attendu a=%g, obtenu a=%g (estNul=%d, b=%d)\n",
                        c.attendu, obtenu, (int)v.estNul(), v["b"].versEntier());
            ++echecs;
        }
    }

    // Un entier rendu sous forme de chaine par SQLite : versNombre doit l'accepter, et sans
    // se laisser perturber par la locale non plus.
    {
        json::Valeur v = json::analyser(R"({"n":"1.5","m":"42"})");
        verifier(v["n"].versNombre(-1) == 1.5, "chaine « 1.5 » lue comme 1,5 et non comme 1");
        verifier(v["m"].versEntier(-1) == 42, "chaine « 42 » lue comme 42");
    }

    // Ce que JSON n'autorise PAS et que strtod acceptait : la lecture a la main doit refuser.
    const char* refus[] = {
        R"({"a":inf})", R"({"a":nan})", R"({"a":0x1f})", R"({"a":+1})",
        R"({"a":.5})",  R"({"a":1.})",  R"({"a":1e})",   R"({"a":-})",
    };
    for (const char* r : refus) {
        json::Valeur v = json::analyser(r);
        const bool ok = v.estNul();
        std::printf("  %-4s refuse %s\n", ok ? "ok" : "ECHEC", r);
        if (!ok) ++echecs;
    }

    // Robustesse : une reponse tronquee ne doit ni lever d'exception ni etre acceptee.
    const char* tronques[] = { "{", R"({"a")", R"({"a":)", R"({"a":1)", R"([1,)", "tru", "" };
    for (const char* tr : tronques) {
        json::Valeur v = json::analyser(tr);
        const bool ok = v.estNul();
        std::printf("  %-4s refuse le tronque [%s]\n", ok ? "ok" : "ECHEC", tr);
        if (!ok) ++echecs;
    }
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::printf("\n== ANALYSEUR JSON ==\n");

    std::setlocale(LC_ALL, "C");
    serie("C");

    // La locale francaise est la raison d'etre de ce test. Si la machine ne l'a pas, on le
    // DIT : un test silencieusement saute est pire qu'un test absent.
    const char* obtenue = std::setlocale(LC_ALL, "fr_FR.UTF-8");
    if (!obtenue) obtenue = std::setlocale(LC_ALL, "fr_CH.UTF-8");
    if (!obtenue) {
        std::printf("\n  ATTENTION : aucune locale francaise sur cette machine — la moitie du\n"
                    "  test ne s'execute pas. run.sh en genere une avec localedef ; si elle\n"
                    "  manque quand meme, le defaut que ce fichier couvre peut revenir sans\n"
                    "  etre vu.\n");
    } else {
        serie(obtenue);
    }

    std::printf("\n%s (%d echec(s))\n",
                echecs == 0 ? "ANALYSEUR JSON : OK" : "ANALYSEUR JSON : ECHEC", echecs);
    return echecs == 0 ? 0 : 1;
}
