// SPDX-License-Identifier: GPL-3.0-or-later
// Lang.h — Internationalisation (fr, en, es, de, it)
// Par défaut : langue du système. Si non supportée → anglais.
// Préférence utilisateur : 0 = Système, 1 = Français, 2 = English, 3 = Español, 4 = Deutsch, 5 = Italiano
#pragma once

#include <string>
#include <string_view>

namespace ui {

enum class Language : int {
    System   = 0,
    French   = 1,
    English  = 2,
    Spanish  = 3,
    German   = 4,
    Italian  = 5,
    Count    = 6
};

// Initialise la langue effective à partir de la préférence (0 = système).
// Appelé au démarrage et après changement dans les paramètres.
void setLanguagePreference(int pref);

// Langue réellement utilisée (jamais System).
Language currentLanguage();

// Code BCP-47 court : "fr", "en", "es", "de", "it"
const char* languageCode();

// Nom de la langue dans sa propre langue (pour le sélecteur)
const wchar_t* languageDisplayName(Language lang);

// Traduction : la clé est la chaîne française originale.
// Si la langue courante est le français, renvoie key tel quel (pointeur inchangé).
// Sinon cherche la traduction ; si absente, renvoie l’anglais, puis la clé.
const wchar_t* tr(const wchar_t* key);

// Variante pour construire des chaînes dynamiques (retourne std::wstring)
std::wstring trw(const wchar_t* key);

// Détection de la langue système (implémentée dans WinMain / QtMain)
// Doit renvoyer French / English / Spanish / German / Italian (jamais System).
Language detectSystemLanguage();

}  // namespace ui
