// SPDX-License-Identifier: GPL-3.0-or-later
// chunked.h — Decodage du Transfer-Encoding: chunked, en std::string pur.
//
// PARTAGE PAR TOUS LES TRANSPORTS, et ce n'est pas un luxe.
// Ce decodage a d'abord ete ecrit pour le transport Qt, par prudence. Le journal du serveur a
// montre que la prudence etait justifiee et le partage necessaire : le bot, dont le transport
// se contentait de prendre « tout ce qui suit les en-tetes », recevait par intermittence du
// JSON entrecoupe de tailles hexadecimales, et le signalait par un « coup refuse » qui ne
// voulait rien dire. Apache passe en blocs des qu'il ne connait pas la longueur a l'avance,
// ce que `php -S` ne fait jamais — d'ou un defaut invisible en test et bien reel en
// production.
//
// C'est aussi la partie la plus facile a ecrire de travers, parce qu'une erreur n'y produit
// pas un echec mais un JSON tronque, que le client prend pour une panne serveur. D'ou la
// forme : une fonction de chaine a chaine, sans socket, testable avec g++ seul
// (core/tests/run.sh).
#pragma once

#include <cstddef>
#include <string>

namespace http {

enum class ResultatBlocs {
    Complet,        // le bloc terminal "0\r\n" a ete rencontre : le corps est entier
    Incomplet,      // le flux s'arrete au milieu : il faut lire davantage
    Malforme        // une taille de bloc illisible : la reponse n'est pas exploitable
};

// Decode 'brut' dans 'corps'. 'corps' est toujours ecrit avec ce qui a pu etre decode, meme
// en cas d'echec, pour qu'un appelant puisse le journaliser.
inline ResultatBlocs decoderBlocs(const std::string& brut, std::string& corps) {
    corps.clear();
    std::size_t i = 0;

    while (true) {
        const std::size_t finTaille = brut.find("\r\n", i);
        if (finTaille == std::string::npos) return ResultatBlocs::Incomplet;

        // La ligne de taille peut porter des EXTENSIONS, separees par un point-virgule :
        //     1a;nom=valeur\r\n
        // Les ignorer est obligatoire — sans cela la conversion hexadecimale echoue et le
        // corps est tronque sans que personne ne le sache.
        std::string ligne = brut.substr(i, finTaille - i);
        const std::size_t pointVirgule = ligne.find(';');
        if (pointVirgule != std::string::npos) ligne.resize(pointVirgule);

        // Rogner les espaces : certains serveurs en glissent autour de la taille.
        std::size_t d = ligne.find_first_not_of(" \t");
        std::size_t f = ligne.find_last_not_of(" \t");
        ligne = (d == std::string::npos) ? std::string() : ligne.substr(d, f - d + 1);

        if (ligne.empty()) return ResultatBlocs::Malforme;

        unsigned long long taille = 0;
        for (char c : ligne) {
            int chiffre;
            if (c >= '0' && c <= '9')      chiffre = c - '0';
            else if (c >= 'a' && c <= 'f') chiffre = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') chiffre = c - 'A' + 10;
            else return ResultatBlocs::Malforme;
            // 16 Mio suffisent tres largement pour une reponse d'api.php, et cette borne
            // evite qu'une taille absurde ne fasse exploser l'allocation.
            taille = taille * 16 + (unsigned)chiffre;
            if (taille > (16ull << 20)) return ResultatBlocs::Malforme;
        }

        // Bloc terminal : le corps est complet. Les en-tetes de queue eventuels qui suivent
        // ne nous interessent pas.
        if (taille == 0) return ResultatBlocs::Complet;

        const std::size_t debutDonnees = finTaille + 2;
        // Il faut les donnees ET le CRLF qui les suit : sans ce +2, un bloc arrive juste au
        // bord serait declare complet alors que son terminateur manque.
        if (debutDonnees + taille + 2 > brut.size()) {
            // On rend quand meme ce qui est lisible, mais on le signale.
            if (debutDonnees < brut.size()) corps += brut.substr(debutDonnees);
            return ResultatBlocs::Incomplet;
        }

        corps += brut.substr(debutDonnees, (std::size_t)taille);
        i = debutDonnees + (std::size_t)taille + 2;
    }
}

} // namespace http
