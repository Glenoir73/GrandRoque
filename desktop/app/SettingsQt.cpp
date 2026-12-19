// SPDX-License-Identifier: GPL-3.0-or-later
// SettingsQt.cpp — Préférences sous Linux : QSettings « QuidamTools / Echecs »
// (~/.config/QuidamTools/Echecs.conf), le même fichier que l'ancienne interface Qt.
#include "Settings.h"
#include "../ui/Host.h"

#include <QSettings>
#include <QString>

namespace {
QSettings prefs() { return QSettings(QStringLiteral("QuidamTools"), QStringLiteral("Echecs")); }
std::wstring ws(const QString& s) { return ui::fromUtf8(s.toUtf8().toStdString()); }
QString qs(const std::wstring& w) { return QString::fromUtf8(ui::toUtf8(w).c_str()); }
}  // namespace

void Settings::load() {
    QSettings s = prefs();
    auto num = [&](const char* k, int def) { return s.value(QString::fromLatin1(k), def).toInt(); };
    themeMode    = num("ThemeMode", themeMode);
    boardTheme   = num("ThemeDamier", boardTheme);
    level        = num("Niveau", level);
    showCoords   = num("Coordonnees", showCoords) != 0;
    showEval     = num("ShowEval", showEval) != 0;
    showBestMove = num("ShowBestMove", showBestMove) != 0;
    animate      = num("Animate", animate) != 0;
    autoQueen    = num("AutoQueen", autoQueen) != 0;
    sounds       = num("Sounds", sounds) != 0;
    flipped      = num("Flipped", flipped) != 0;
    language     = num("LangueInterface", language);
    onlinePseudo = ws(s.value(QStringLiteral("Pseudo")).toString());
    onlineServer = ws(s.value(QStringLiteral("Serveur")).toString());
}

void Settings::save() const {
    QSettings s = prefs();
    s.setValue(QStringLiteral("ThemeMode"), themeMode);
    s.setValue(QStringLiteral("ThemeDamier"), boardTheme);
    s.setValue(QStringLiteral("Niveau"), level);
    s.setValue(QStringLiteral("Coordonnees"), int(showCoords));
    s.setValue(QStringLiteral("ShowEval"), int(showEval));
    s.setValue(QStringLiteral("ShowBestMove"), int(showBestMove));
    s.setValue(QStringLiteral("Animate"), int(animate));
    s.setValue(QStringLiteral("AutoQueen"), int(autoQueen));
    s.setValue(QStringLiteral("Sounds"), int(sounds));
    s.setValue(QStringLiteral("Flipped"), int(flipped));
    s.setValue(QStringLiteral("LangueInterface"), language);
    s.setValue(QStringLiteral("Pseudo"), qs(onlinePseudo));
    // Serveur par défaut : aucune valeur enregistrée, pour suivre un changement d'adresse futur
    if (onlineServer.empty()) s.remove(QStringLiteral("Serveur"));
    else s.setValue(QStringLiteral("Serveur"), qs(onlineServer));
}
