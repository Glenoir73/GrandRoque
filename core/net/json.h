// SPDX-License-Identifier: GPL-3.0-or-later
// json.h — Analyseur JSON minimal, suffisant pour les reponses d'api.php.
//
// POURQUOI ECRIRE CECI PLUTOT QUE PRENDRE UNE BIBLIOTHEQUE
// Le projet n'a aucune dependance externe sur aucune de ses plateformes : ni Visual Studio, ni
// le NDK, ni Emscripten n'ont besoin d'installer quoi que ce soit. Introduire nlohmann/json
// pour lire quelques centaines d'octets de reponse casserait cette propriete pour un gain nul.
//
// Ce qu'il sait faire : objets, tableaux, chaines (avec \uXXXX), nombres, booleens, null.
// Ce qu'il ne fait pas : ecrire du JSON (on n'en produit qu'une ligne, formee a la main), ni
// signaler ou se trouve une erreur (une reponse mal formee est une panne serveur, pas une
// situation a diagnostiquer finement cote client).
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace json {

class Valeur;
using Objet  = std::map<std::string, Valeur>;
using Tableau = std::vector<Valeur>;

enum class Type { Nul, Booleen, Nombre, Chaine, Tableau, Objet };

class Valeur {
public:
    Valeur() = default;
    explicit Valeur(bool b)                : m_type(Type::Booleen), m_booleen(b) {}
    explicit Valeur(double d)              : m_type(Type::Nombre), m_nombre(d) {}
    explicit Valeur(std::string s)         : m_type(Type::Chaine), m_chaine(std::move(s)) {}
    explicit Valeur(Tableau t)             : m_type(Type::Tableau), m_tableau(std::move(t)) {}
    explicit Valeur(Objet o)               : m_type(Type::Objet), m_objet(std::move(o)) {}

    Type type() const { return m_type; }
    bool estNul() const { return m_type == Type::Nul; }

    // Accesseurs tolerants : un type inattendu rend la valeur par defaut plutot que de lever
    // une exception. Cote client, une reponse incomplete doit degrader l'affichage, pas faire
    // tomber l'application.
    bool        versBool(bool defaut = false) const;
    double      versNombre(double defaut = 0.0) const;
    int         versEntier(int defaut = 0) const;
    std::string versChaine(const std::string& defaut = "") const;

    const Tableau& tableau() const;
    const Objet&   objet() const;

    // Champ d'un objet. Retourne une valeur nulle si absent, ce qui permet d'enchainer :
    //   v["game"]["id"].versEntier()
    const Valeur& operator[](const std::string& cle) const;
    const Valeur& operator[](size_t index) const;

    size_t taille() const;
    bool   contient(const std::string& cle) const;

private:
    Type        m_type = Type::Nul;
    bool        m_booleen = false;
    double      m_nombre = 0.0;
    std::string m_chaine;
    Tableau     m_tableau;
    Objet       m_objet;
};

// Analyse un document. Retourne une valeur nulle si le texte n'est pas du JSON valide.
Valeur analyser(const std::string& texte);

// Echappe une chaine pour l'inserer dans un document JSON (sans les guillemets englobants).
std::string echapper(const std::string& s);

// Encode une chaine pour un parametre d'URL (percent-encoding).
std::string encoderUrl(const std::string& s);

} // namespace json
