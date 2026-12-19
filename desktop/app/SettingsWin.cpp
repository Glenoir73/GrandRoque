// SPDX-License-Identifier: GPL-3.0-or-later
// SettingsWin.cpp — Préférences dans le registre : HKCU\Software\QuidamTools\Echecs
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "Settings.h"

namespace {
const wchar_t* KEY = L"Software\\QuidamTools\\Echecs";

DWORD readDword(HKEY key, const wchar_t* name, DWORD def) {
    DWORD v = 0, size = sizeof(v), type = 0;
    if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(&v), &size) == ERROR_SUCCESS && type == REG_DWORD)
        return v;
    return def;
}
void writeDword(HKEY key, const wchar_t* name, DWORD v) {
    RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), sizeof(v));
}
std::wstring readString(HKEY key, const wchar_t* name) {
    wchar_t buf[512] = {};
    DWORD size = sizeof(buf) - sizeof(wchar_t), type = 0;
    if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(buf), &size) == ERROR_SUCCESS && type == REG_SZ)
        return std::wstring(buf);
    return {};
}
void writeString(HKEY key, const wchar_t* name, const std::wstring& v) {
    RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(v.c_str()), DWORD((v.size() + 1) * sizeof(wchar_t)));
}
}  // namespace

void Settings::load() {
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, KEY, 0, KEY_READ, &key) != ERROR_SUCCESS) return;
    themeMode    = int(readDword(key, L"ThemeMode", DWORD(themeMode)));
    boardTheme   = int(readDword(key, L"ThemeDamier", DWORD(boardTheme)));
    level        = int(readDword(key, L"Niveau", DWORD(level)));
    showCoords   = readDword(key, L"Coordonnees", showCoords) != 0;
    showEval     = readDword(key, L"ShowEval", showEval) != 0;
    showBestMove = readDword(key, L"ShowBestMove", showBestMove) != 0;
    animate      = readDword(key, L"Animate", animate) != 0;
    autoQueen    = readDword(key, L"AutoQueen", autoQueen) != 0;
    sounds       = readDword(key, L"Sounds", sounds) != 0;
    flipped      = readDword(key, L"Flipped", flipped) != 0;
    language     = int(readDword(key, L"LangueInterface", DWORD(language)));
    onlinePseudo = readString(key, L"Pseudo");
    onlineServer = readString(key, L"Serveur");
    RegCloseKey(key);
}

void Settings::save() const {
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, KEY, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return;
    writeDword(key, L"ThemeMode", DWORD(themeMode));
    writeDword(key, L"ThemeDamier", DWORD(boardTheme));
    writeDword(key, L"Niveau", DWORD(level));
    writeDword(key, L"Coordonnees", showCoords);
    writeDword(key, L"ShowEval", showEval);
    writeDword(key, L"ShowBestMove", showBestMove);
    writeDword(key, L"Animate", animate);
    writeDword(key, L"AutoQueen", autoQueen);
    writeDword(key, L"Sounds", sounds);
    writeDword(key, L"Flipped", flipped);
    writeDword(key, L"LangueInterface", DWORD(language));
    writeString(key, L"Pseudo", onlinePseudo);
    // Serveur par défaut : aucune valeur enregistrée, pour suivre un changement d'adresse futur
    if (!onlineServer.empty()) writeString(key, L"Serveur", onlineServer);
    else RegDeleteValueW(key, L"Serveur");
    RegCloseKey(key);
}
