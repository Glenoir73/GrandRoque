// SPDX-License-Identifier: GPL-3.0-or-later
// trace.h — Trace de diagnostic du jeu en ligne, activee par la variable d'environnement
// ECHECS_TRACE. Desactivee, elle ne coute qu'un test de booleen deja calcule.
//
// POURQUOI DANS core/ ET PAS DANS CHAQUE CLIENT
// Un defaut du jeu en ligne se diagnostique a deux endroits : ce que le transport a RECU, et
// ce que le client en a FAIT. Le premier est propre a chaque plateforme, le second est commun.
// Tracer uniquement cote transport laisse exactement le trou qui a coute une demi-journee sur
// le portage Qt : le corps affiche etait valide, et le client le refusait quand meme.
//
// Elle sort sur stderr, jamais dans l'interface. Sous Windows, stderr d'une application
// graphique n'aboutit nulle part par defaut : lancer depuis un terminal, ou rediriger.
#pragma once

#include <cstdarg>
#include <cstdio>
#include <cstdlib>

namespace online {

inline bool traceActive() {
    static const bool actif = [] {
        const char* v = std::getenv("ECHECS_TRACE");
        return v && *v && *v != '0';
    }();
    return actif;
}

inline void trace(const char* format, ...) {
    if (!traceActive()) return;
    std::fprintf(stderr, "[trace] ");
    va_list args;
    va_start(args, format);
    std::vfprintf(stderr, format, args);
    va_end(args);
    std::fprintf(stderr, "\n");
}

} // namespace online
