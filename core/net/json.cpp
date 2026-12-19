// SPDX-License-Identifier: GPL-3.0-or-later
#include "json.h"
#include <cstdlib>
#include <cstdio>

namespace json {

static const Valeur VALEUR_NULLE;
static const Tableau TABLEAU_VIDE;
static const Objet OBJET_VIDE;

// lireNombreJson — lit un nombre selon la grammaire JSON, SANS laisser la locale s'en meler.
//
// CE QUE REMPLACE CETTE FONCTION, ET POURQUOI
// L'ancienne version appelait std::strtod directement sur le texte. Or strtod depend de
// LC_NUMERIC : en francais, le separateur decimal est la VIRGULE. Sur « "game_id":62, »
// la glibc lit 62, prend la virgule pour un separateur decimal et la CONSOMME sans revenir
// en arriere. L'analyseur reprenait donc apres la virgule, trouvait un guillemet la ou il
// attendait une virgule, et rejetait l'objet entier.
//
// Un programme C++ demarre en locale « C » et n'etait donc pas touche — mais Qt appelle
// setlocale(LC_ALL, "") en construisant QApplication. D'ou un defaut visible uniquement
// dans la version Qt, sur un systeme francophone, et uniquement sur les reponses portant
// un nombre suivi d'une virgule : « game_id » valant null passait, « game_id » valant 62
// cassait le sondage et laissait le joueur bloque sur le lobby apres un defi accepte.
//
// JSON n'a qu'une seule ecriture des nombres, le point decimal, en toutes langues. La lire
// a la main est donc non seulement plus sur, mais plus juste : strtod acceptait aussi
// « inf », « nan », « 0x1f » et « +1 », qui ne sont pas du JSON.
static bool lireNombreJson(const std::string& t, size_t& i, double& sortie) {
    const size_t debut = i;
    bool negatif = false;
    if (i < t.size() && t[i] == '-') { negatif = true; i++; }

    if (i >= t.size() || t[i] < '0' || t[i] > '9') { i = debut; return false; }

    // Partie entiere en arithmetique entiere : exacte jusqu'a 2^63, ce qui couvre tous les
    // entiers du protocole (identifiants, compteurs, scores) sans jamais passer par un
    // flottant.
    unsigned long long entier = 0;
    int chiffres = 0;
    bool depasse = false;
    while (i < t.size() && t[i] >= '0' && t[i] <= '9') {
        if (entier > 1844674407370955161ULL) depasse = true;
        else { entier = entier * 10 + (unsigned)(t[i] - '0'); chiffres++; }
        i++;
    }

    long long exposantDecimal = 0;
    bool fractionnaire = false;
    if (i < t.size() && t[i] == '.') {
        i++;
        if (i >= t.size() || t[i] < '0' || t[i] > '9') { i = debut; return false; }
        fractionnaire = true;
        while (i < t.size() && t[i] >= '0' && t[i] <= '9') {
            if (entier <= 1844674407370955161ULL) {
                entier = entier * 10 + (unsigned)(t[i] - '0');
                exposantDecimal--;
            } else depasse = true;
            i++;
        }
    }

    if (i < t.size() && (t[i] == 'e' || t[i] == 'E')) {
        i++;
        bool expNegatif = false;
        if (i < t.size() && (t[i] == '+' || t[i] == '-')) { expNegatif = (t[i] == '-'); i++; }
        if (i >= t.size() || t[i] < '0' || t[i] > '9') { i = debut; return false; }
        long long exp = 0;
        while (i < t.size() && t[i] >= '0' && t[i] <= '9') {
            if (exp < 100000) exp = exp * 10 + (t[i] - '0');
            i++;
        }
        exposantDecimal += expNegatif ? -exp : exp;
        fractionnaire = true;
    }

    if (depasse) {
        // Un nombre plus grand que ce qu'un entier 64 bits porte : on perd de la precision,
        // mais le protocole n'en produit pas. Mieux vaut une valeur approchee qu'un rejet
        // de toute la reponse.
        sortie = negatif ? -1e308 : 1e308;
        return true;
    }

    double valeurLue = (double)entier;
    // Multiplier ou diviser par 10 pas a pas : exact tant que l'exposant est petit, ce qui
    // est le cas ici, et sans aucune fonction sensible a la locale.
    for (long long k = 0; k < exposantDecimal; k++)  valeurLue *= 10.0;
    for (long long k = 0; k > exposantDecimal; k--)  valeurLue /= 10.0;
    (void)chiffres; (void)fractionnaire;

    sortie = negatif ? -valeurLue : valeurLue;
    return true;
}



bool Valeur::versBool(bool defaut) const {
    if (m_type == Type::Booleen) return m_booleen;
    if (m_type == Type::Nombre)  return m_nombre != 0.0;
    return defaut;
}

double Valeur::versNombre(double defaut) const {
    if (m_type == Type::Nombre)  return m_nombre;
    if (m_type == Type::Booleen) return m_booleen ? 1.0 : 0.0;
    // api.php renvoie parfois un entier sous forme de chaine (colonnes SQLite) : on l'accepte.
    // Par lireNombreJson et non par strtod, pour la meme raison : strtod suit LC_NUMERIC, et
    // « 1.5 » lu en locale francaise rendrait 1.
    if (m_type == Type::Chaine && !m_chaine.empty()) {
        size_t j = 0;
        double d = 0.0;
        if (lireNombreJson(m_chaine, j, d)) return d;
    }
    return defaut;
}

int Valeur::versEntier(int defaut) const {
    if (m_type == Type::Nul) return defaut;
    return (int)versNombre((double)defaut);
}

std::string Valeur::versChaine(const std::string& defaut) const {
    return (m_type == Type::Chaine) ? m_chaine : defaut;
}

const Tableau& Valeur::tableau() const {
    return (m_type == Type::Tableau) ? m_tableau : TABLEAU_VIDE;
}

const Objet& Valeur::objet() const {
    return (m_type == Type::Objet) ? m_objet : OBJET_VIDE;
}

const Valeur& Valeur::operator[](const std::string& cle) const {
    if (m_type != Type::Objet) return VALEUR_NULLE;
    auto it = m_objet.find(cle);
    return (it == m_objet.end()) ? VALEUR_NULLE : it->second;
}

const Valeur& Valeur::operator[](size_t index) const {
    if (m_type != Type::Tableau || index >= m_tableau.size()) return VALEUR_NULLE;
    return m_tableau[index];
}

size_t Valeur::taille() const {
    if (m_type == Type::Tableau) return m_tableau.size();
    if (m_type == Type::Objet)   return m_objet.size();
    if (m_type == Type::Chaine)  return m_chaine.size();
    return 0;
}

bool Valeur::contient(const std::string& cle) const {
    return m_type == Type::Objet && m_objet.find(cle) != m_objet.end();
}

// ===== Analyse =====

namespace {

struct Analyseur {
    const std::string& t;
    size_t i = 0;
    bool   echoue = false;

    explicit Analyseur(const std::string& texte) : t(texte) {}

    void sauterBlancs() {
        while (i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == '\n' || t[i] == '\r')) i++;
    }

    bool consommer(char c) {
        sauterBlancs();
        if (i < t.size() && t[i] == c) { i++; return true; }
        echoue = true;
        return false;
    }

    bool motClef(const char* mot) {
        size_t n = 0;
        while (mot[n]) n++;
        // Borner AVANT de comparer : std::string::compare leve std::out_of_range si la
        // position depasse la taille, et une reponse tronquee ne doit pas lever d'exception
        // dans un fil reseau qui n'en attrape aucune.
        if (i > t.size() || t.size() - i < n) return false;
        if (t.compare(i, n, mot) != 0) return false;
        i += n;
        return true;
    }

    // Encode un point de code en UTF-8. Les reponses contiennent des pseudonymes, donc
    // potentiellement des accents echappes en \uXXXX par json_encode de PHP.
    static void ajouterUtf8(std::string& sortie, unsigned int cp) {
        if (cp < 0x80) {
            sortie += (char)cp;
        } else if (cp < 0x800) {
            sortie += (char)(0xC0 | (cp >> 6));
            sortie += (char)(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            sortie += (char)(0xE0 | (cp >> 12));
            sortie += (char)(0x80 | ((cp >> 6) & 0x3F));
            sortie += (char)(0x80 | (cp & 0x3F));
        } else {
            sortie += (char)(0xF0 | (cp >> 18));
            sortie += (char)(0x80 | ((cp >> 12) & 0x3F));
            sortie += (char)(0x80 | ((cp >> 6) & 0x3F));
            sortie += (char)(0x80 | (cp & 0x3F));
        }
    }

    unsigned int quatreHexa() {
        unsigned int v = 0;
        for (int k = 0; k < 4 && i < t.size(); k++, i++) {
            char c = t[i];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
            else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
            else { echoue = true; return 0; }
        }
        return v;
    }

    std::string chaine() {
        std::string s;
        if (!consommer('"')) return s;
        while (i < t.size()) {
            char c = t[i++];
            if (c == '"') return s;
            if (c != '\\') { s += c; continue; }
            if (i >= t.size()) break;
            char e = t[i++];
            switch (e) {
                case '"':  s += '"';  break;
                case '\\': s += '\\'; break;
                case '/':  s += '/';  break;
                case 'b':  s += '\b'; break;
                case 'f':  s += '\f'; break;
                case 'n':  s += '\n'; break;
                case 'r':  s += '\r'; break;
                case 't':  s += '\t'; break;
                case 'u': {
                    unsigned int cp = quatreHexa();
                    // Paire de substitution UTF-16 : PHP echappe ainsi les caracteres hors
                    // du plan de base (emoji dans un pseudonyme, par exemple).
                    if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < t.size() &&
                        t[i] == '\\' && t[i + 1] == 'u') {
                        i += 2;
                        unsigned int bas = quatreHexa();
                        if (bas >= 0xDC00 && bas <= 0xDFFF)
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (bas - 0xDC00);
                    }
                    ajouterUtf8(s, cp);
                    break;
                }
                default: echoue = true; return s;
            }
        }
        echoue = true;
        return s;
    }

    // Lit un nombre a la position courante. Le travail est dans lireNombreJson(), hors de
    // l'analyseur, parce que versNombre() en a besoin aussi.
    bool nombre(double& sortie) { return lireNombreJson(t, i, sortie); }

    Valeur valeur() {
        sauterBlancs();
        if (echoue || i >= t.size()) { echoue = true; return Valeur(); }

        char c = t[i];
        if (c == '"') return Valeur(chaine());
        if (c == '{') {
            i++;
            Objet o;
            sauterBlancs();
            if (i < t.size() && t[i] == '}') { i++; return Valeur(std::move(o)); }
            while (!echoue) {
                sauterBlancs();
                std::string cle = chaine();
                if (echoue || !consommer(':')) break;
                o[cle] = valeur();
                sauterBlancs();
                if (i < t.size() && t[i] == ',') { i++; continue; }
                consommer('}');
                break;
            }
            return echoue ? Valeur() : Valeur(std::move(o));
        }
        if (c == '[') {
            i++;
            Tableau a;
            sauterBlancs();
            if (i < t.size() && t[i] == ']') { i++; return Valeur(std::move(a)); }
            while (!echoue) {
                a.push_back(valeur());
                sauterBlancs();
                if (i < t.size() && t[i] == ',') { i++; continue; }
                consommer(']');
                break;
            }
            return echoue ? Valeur() : Valeur(std::move(a));
        }
        if (motClef("true"))  return Valeur(true);
        if (motClef("false")) return Valeur(false);
        if (motClef("null"))  return Valeur();

        // Nombre
        double d = 0.0;
        if (!nombre(d)) { echoue = true; return Valeur(); }
        return Valeur(d);
    }
};

} // namespace

Valeur analyser(const std::string& texte) {
    Analyseur a(texte);
    Valeur v = a.valeur();
    return a.echoue ? Valeur() : v;
}

std::string echapper(const std::string& s) {
    std::string r;
    for (unsigned char c : s) {
        switch (c) {
            case '"':  r += "\\\""; break;
            case '\\': r += "\\\\"; break;
            case '\n': r += "\\n";  break;
            case '\r': r += "\\r";  break;
            case '\t': r += "\\t";  break;
            default:
                if (c < 0x20) { char tampon[8]; snprintf(tampon, sizeof(tampon), "\\u%04x", c); r += tampon; }
                else r += (char)c;
        }
    }
    return r;
}

std::string encoderUrl(const std::string& s) {
    static const char* HEXA = "0123456789ABCDEF";
    std::string r;
    for (unsigned char c : s) {
        bool sur = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                   (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~';
        if (sur) r += (char)c;
        else { r += '%'; r += HEXA[c >> 4]; r += HEXA[c & 0xF]; }
    }
    return r;
}

} // namespace json
