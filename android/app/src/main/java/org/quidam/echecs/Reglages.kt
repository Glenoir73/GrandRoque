// SPDX-License-Identifier: GPL-3.0-or-later
package org.quidam.echecs

import android.content.Context
import androidx.compose.ui.graphics.Color

/** Mode clair / sombre de l'application. */
enum class ModeTheme { SYSTEME, CLAIR, SOMBRE }

/**
 * Réglages de l'application, mêmes options que les versions Windows, Linux et web.
 * Conservés dans les SharedPreferences « echecs ».
 */
data class Reglages(
    val modeTheme: ModeTheme = ModeTheme.SYSTEME,
    val themeDamier: Int = 0,
    val niveau: Niveau = Niveau.MOYEN,
    val afficherEval: Boolean = false,
    val afficherMeilleur: Boolean = false,
    val coordonnees: Boolean = true,
    val promotionAuto: Boolean = false,
    val sons: Boolean = true,
    val langue: LangueApp = LangueApp.SYSTEME,
    val joueurBlanc: Boolean = true,
)

class DepotReglages(context: Context) {
    private val prefs = context.getSharedPreferences("echecs", Context.MODE_PRIVATE)

    fun lire(): Reglages = Reglages(
        modeTheme = ModeTheme.entries.getOrElse(prefs.getInt("modeTheme", 0)) { ModeTheme.SYSTEME },
        themeDamier = prefs.getInt("theme", 0).coerceIn(0, ThemesDamier.lastIndex),
        niveau = Niveau.entries.getOrElse(prefs.getInt("niveau", Niveau.MOYEN.ordinal)) { Niveau.MOYEN },
        afficherEval = prefs.getBoolean("afficherEval", false),
        afficherMeilleur = prefs.getBoolean("afficherMeilleur", false),
        coordonnees = prefs.getBoolean("coordonnees", true),
        promotionAuto = prefs.getBoolean("promotionAuto", false),
        sons = prefs.getBoolean("sons", true),
        langue = LangueApp.entries.getOrElse(prefs.getInt("langue", 0)) { LangueApp.SYSTEME },
        joueurBlanc = prefs.getBoolean("joueurBlanc", true),
    )

    fun ecrire(r: Reglages) {
        prefs.edit()
            .putInt("modeTheme", r.modeTheme.ordinal)
            .putInt("theme", r.themeDamier)
            .putInt("niveau", r.niveau.ordinal)
            .putBoolean("afficherEval", r.afficherEval)
            .putBoolean("afficherMeilleur", r.afficherMeilleur)
            .putBoolean("coordonnees", r.coordonnees)
            .putBoolean("promotionAuto", r.promotionAuto)
            .putBoolean("sons", r.sons)
            .putInt("langue", r.langue.ordinal)
            .putBoolean("joueurBlanc", r.joueurBlanc)
            .apply()
    }
}

/** Couleurs d'un échiquier, pour le mode clair et le mode sombre. */
data class ThemeDamier(
    val claireJour: Color, val sombreJour: Color,
    val claireNuit: Color, val sombreNuit: Color,
) {
    fun claire(nuit: Boolean) = if (nuit) claireNuit else claireJour
    fun sombre(nuit: Boolean) = if (nuit) sombreNuit else sombreJour
}

/**
 * Mêmes thèmes, dans le même ordre, que `BOARD_THEMES` des versions Windows, Linux et web :
 * Vert, Bois, Bleu, Gris, Brun.
 */
val ThemesDamier = listOf(
    ThemeDamier(Color(0xFFEEEED2), Color(0xFF769656), Color(0xFFB8B6A3), Color(0xFF4B7042)),
    ThemeDamier(Color(0xFFE8D9C3), Color(0xFFA47449), Color(0xFFC9B491), Color(0xFF7C5A3A)),
    ThemeDamier(Color(0xFFDEE3E6), Color(0xFF8CA2AD), Color(0xFFA8B4BB), Color(0xFF5F7683)),
    ThemeDamier(Color(0xFFE8E8E8), Color(0xFFA0A0A0), Color(0xFFB0B0B0), Color(0xFF6E6E6E)),
    ThemeDamier(Color(0xFFF0D9B5), Color(0xFFB58863), Color(0xFFC9AD86), Color(0xFF8C6544)),
)
