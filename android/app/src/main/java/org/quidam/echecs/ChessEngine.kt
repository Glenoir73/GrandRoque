// SPDX-License-Identifier: GPL-3.0-or-later
package org.quidam.echecs

/**
 * Accès au code commun de `core/`, à travers JNI.
 *
 * Les méthodes `native*` sont déclarées ici et implémentées dans `cpp/jni_bridge.cpp` ;
 * leurs noms doivent correspondre exactement, y compris le paquet, car JNI résout les symboles
 * par leur nom complet (`Java_org_quidam_echecs_ChessEngine_nativeBoard`).
 *
 * **Aucune règle du jeu dans ce fichier.** Coups légaux, notation, détection de nulle,
 * annulation, analyse : tout vient du C++ partagé avec les versions Windows et Linux.
 */
object ChessEngine {

    init { System.loadLibrary("echecs") }

    // ===== Déclarations natives =====
    private external fun nativeInit(langue: Int)
    private external fun nativeSetLanguage(langue: Int)
    private external fun nativeNewGame(joueurBlanc: Boolean)
    private external fun nativeSetLevel(niveau: Int)
    private external fun nativeBoard(): String
    private external fun nativeFen(): String
    private external fun nativeIsPlayerTurn(): Boolean
    private external fun nativePlayerIsWhite(): Boolean
    private external fun nativeStatus(): Int
    private external fun nativeCheckSquare(): Int
    private external fun nativeDestinations(from: Int): IntArray
    private external fun nativeIsPromotion(from: Int, to: Int): Boolean
    private external fun nativePlay(from: Int, to: Int, promo: Int): Boolean
    private external fun nativeEngineMove(): Int
    private external fun nativeCanUndo(): Boolean
    private external fun nativeUndo(): Boolean
    private external fun nativeLastMove(): Int
    private external fun nativeNotations(): Array<String>
    private external fun nativeStop()
    private external fun nativeCancelAnalyses(jusqua: Int)
    private external fun nativeAnalyse(fen: String, tempsMs: Int, id: Int, ecouteur: EcouteurAnalyse?): String

    // ===== Surface utilisée par l'interface =====

    /** À appeler une fois au démarrage. */
    fun init(langue: Langue) = nativeInit(langue.ordinal)

    /** Langue de la notation des coups (lettres des pièces). */
    fun definirLangue(langue: Langue) = nativeSetLanguage(langue.ordinal)

    fun nouvellePartie(joueurBlanc: Boolean) = nativeNewGame(joueurBlanc)
    fun definirNiveau(niveau: Niveau) = nativeSetLevel(niveau.ordinal)

    /** 64 caractères, index 0 = a1. Majuscule = Blancs, minuscule = Noirs, `.` = vide. */
    fun plateau(): String = nativeBoard()
    fun fen(): String = nativeFen()

    fun auJoueur(): Boolean = nativeIsPlayerTurn()
    fun joueurEstBlanc(): Boolean = nativePlayerIsWhite()

    /** État de la partie, ordinal de `GameState` (core/game/game.h) : 0 = en cours. */
    fun etat(): EtatFin = EtatFin.entries.getOrElse(nativeStatus()) { EtatFin.EN_COURS }

    fun caseEchec(): Int = nativeCheckSquare()
    fun destinations(depuis: Int): IntArray = nativeDestinations(depuis)
    fun estPromotion(de: Int, vers: Int): Boolean = nativeIsPromotion(de, vers)

    fun jouer(de: Int, vers: Int, promotion: Piece? = null): Boolean =
        nativePlay(de, vers, promotion?.ordinalMoteur ?: -1)

    /**
     * Cherche **et** joue le coup de l'ordinateur ; retourne le coup joué, ou `null`.
     * Bloquant : à n'appeler que depuis `Dispatchers.Default`.
     */
    fun coupDuMoteur(): Coup? = Coup.depuisCode(nativeEngineMove())

    fun peutAnnuler(): Boolean = nativeCanUndo()
    fun annuler(): Boolean = nativeUndo()
    fun dernierCoup(): Coup? = Coup.depuisCode(nativeLastMove())
    fun notations(): List<String> = nativeNotations().toList()

    /** Interrompt la recherche de l'ordinateur en cours (rend la main immédiatement). */
    fun arreter() = nativeStop()

    /** Arrête toutes les analyses de numéro ≤ [jusqua], en cours ou à venir. Immédiat. */
    fun annulerAnalyses(jusqua: Int) = nativeCancelAnalyses(jusqua)

    /**
     * Analyse à pleine force (évaluation, meilleur coup), comme sous Windows et Linux.
     *
     * [fen] vide = position de la partie solo (avec son historique, pour les répétitions).
     * L'écouteur est appelé à chaque profondeur terminée, depuis le fil appelant. Bloquant
     * jusqu'à [tempsMs] : à n'appeler que depuis `Dispatchers.Default`. Rend `null` si
     * l'analyse a été annulée avant de commencer.
     */
    fun analyser(fen: String, tempsMs: Int, id: Int, ecouteur: EcouteurAnalyse?): ResultatAnalyse? {
        val r = nativeAnalyse(fen, tempsMs, id, ecouteur)
        if (r.isEmpty()) return null
        val c = r.split(';', limit = 7)
        if (c.size < 7) return null
        return ResultatAnalyse(
            coup = Coup.depuisCode(c[0].toIntOrNull() ?: -1),
            scoreTrait = c[1].toIntOrNull() ?: 0,
            mat = c[2].toIntOrNull() ?: 0,
            profondeur = c[3].toIntOrNull() ?: 0,
            noeuds = c[4].toLongOrNull() ?: 0L,
            legaux = c[5].toIntOrNull() ?: 0,
            notation = c[6],
        )
    }
}

/** Appelé par le C++ à chaque profondeur d'analyse terminée (signature fixée par JNI). */
fun interface EcouteurAnalyse {
    fun onInfo(profondeur: Int, scoreCp: Int, mat: Int, coup: Int, notation: String, noeuds: Long, tempsMs: Int)
}

/** Scores du point de vue du camp AU TRAIT ; mat > 0 : il mate en N, < 0 : il est maté. */
data class ResultatAnalyse(
    val coup: Coup?,
    val scoreTrait: Int,
    val mat: Int,
    val profondeur: Int,
    val noeuds: Long,
    val legaux: Int,
    val notation: String,
)

/** Doit suivre l'ordre de `enum class Langue` dans `core/game/langue.h`. */
enum class Langue { FR, EN, DE, IT, ES }

/** Doit suivre l'ordre de `enum class Level` dans `core/game/game.h`. */
enum class Niveau { DEBUTANT, FACILE, MOYEN, AVANCE }

/** Doit suivre l'ordre de `enum class GameState` dans `core/game/game.h`. */
enum class EtatFin {
    EN_COURS, MAT_BLANCS_GAGNENT, MAT_NOIRS_GAGNENT, PAT,
    NULLE_REPETITION, NULLE_CINQUANTE, NULLE_MATERIEL
}

/** Doit suivre l'ordre de `enum PieceType` dans `core/engine/bitboard.h`. */
enum class Piece(val ordinalMoteur: Int) {
    PION(0), CAVALIER(1), FOU(2), TOUR(3), DAME(4), ROI(5)
}

/** Un coup, tel que l'encode le pont JNI : départ, arrivée, promotion éventuelle. */
data class Coup(val de: Int, val vers: Int, val promotion: Piece?) {
    companion object {
        fun depuisCode(code: Int): Coup? {
            if (code < 0) return null
            val promo = (code shr 12) and 7
            return Coup(
                de = code and 63,
                vers = (code shr 6) and 63,
                promotion = Piece.entries.firstOrNull { it.ordinalMoteur == promo }
            )
        }
    }
}
