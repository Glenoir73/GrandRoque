// SPDX-License-Identifier: GPL-3.0-or-later
package org.quidam.echecs

import android.os.SystemClock
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.util.concurrent.atomic.AtomicInteger

/**
 * Analyse en continu pendant votre tour (évaluation et meilleur coup), comme sous Windows,
 * Linux et sur le web : elle démarre dès que la position change, s'approfondit jusqu'à
 * [DUREE_ANALYSE_MS] et s'arrête aussitôt qu'un coup est joué.
 *
 * [cle] identifie la position analysée (sa FEN) : un résultat arrivé pour une autre position
 * est ignoré.
 */
data class EtatAnalyse(
    val cle: String = "",
    val enCours: Boolean = false,
    val terminee: Boolean = false,
    val profondeur: Int = 0,
    /** Centipions du point de vue des BLANCS. */
    val scoreBlancs: Int = 0,
    /** Mat du point de vue des BLANCS : N > 0 les Blancs matent en N, < 0 les Noirs. */
    val matBlancs: Int = 0,
    val coup: Coup? = null,
    val notation: String = "",
    val noeuds: Long = 0,
    val legaux: Int = -1,
    val debut: Long = 0,
    val duree: Long = 0,
) {
    val connue: Boolean get() = profondeur > 0 || terminee
}

class AnalyseMoteur(private val scope: CoroutineScope) {

    var etat by mutableStateOf(EtatAnalyse())
        private set

    private var job: Job? = null
    private var idCourant = 0

    /**
     * Demande l'analyse de la position [cle] ([fen] vide = partie solo) si [active], sinon
     * arrête l'analyse en cours. Sans effet si cette position est déjà analysée.
     */
    fun demander(cle: String, fen: String, blancAuTrait: Boolean, active: Boolean) {
        if (!active) {
            arreter()
            if (etat.cle != cle) etat = EtatAnalyse(cle = cle)
            return
        }
        if (etat.cle == cle && (etat.enCours || etat.terminee)) return
        arreter()
        lancer(cle, fen, blancAuTrait, DUREE_ANALYSE_MS)
    }

    /** Arrête l'analyse en cours (immédiat) : à appeler avant le coup de l'ordinateur. */
    fun arreter() {
        if (idCourant != 0) ChessEngine.annulerAnalyses(idCourant)
        job?.cancel()
        job = null
        if (etat.enCours) etat = etat.copy(enCours = false)
    }

    /**
     * Meilleur coup pour un indice : celui de l'analyse s'il est déjà assez sûr, sinon une
     * recherche courte. L'analyse continue reprend ensuite.
     */
    suspend fun indice(cle: String, fen: String, blancAuTrait: Boolean): Pair<Coup, String>? {
        val e = etat
        if (e.cle == cle && e.coup != null && (e.terminee || e.profondeur >= 10)) return e.coup to e.notation
        arreter()
        val id = ID.incrementAndGet()
        idCourant = id
        val r = withContext(Dispatchers.Default) { ChessEngine.analyser(fen, DUREE_INDICE_MS, id, null) }
        return r?.coup?.let { it to r.notation }
    }

    private fun lancer(cle: String, fen: String, blancAuTrait: Boolean, dureeMs: Int) {
        val id = ID.incrementAndGet()
        idCourant = id
        val signe = if (blancAuTrait) 1 else -1
        val debut = SystemClock.elapsedRealtime()
        etat = EtatAnalyse(cle = cle, enCours = true, debut = debut)
        job = scope.launch {
            val r = withContext(Dispatchers.Default) {
                ChessEngine.analyser(fen, dureeMs, id, EcouteurAnalyse { prof, score, mat, coup, notation, noeuds, _ ->
                    // Appelé depuis le fil de la recherche : on repasse sur le fil principal.
                    scope.launch {
                        if (idCourant == id && etat.cle == cle) etat = etat.copy(
                            profondeur = prof, scoreBlancs = signe * score, matBlancs = signe * mat,
                            coup = Coup.depuisCode(coup), notation = notation, noeuds = noeuds,
                        )
                    }
                })
            }
            if (idCourant != id || etat.cle != cle) return@launch
            etat = if (r == null) etat.copy(enCours = false) else etat.copy(
                enCours = false, terminee = true,
                profondeur = if (r.legaux > 0) r.profondeur else etat.profondeur,
                scoreBlancs = signe * r.scoreTrait, matBlancs = signe * r.mat,
                coup = r.coup, notation = r.notation, noeuds = r.noeuds, legaux = r.legaux,
                duree = SystemClock.elapsedRealtime() - debut,
            )
        }
    }

    companion object {
        /** Numéros d'analyse croissants pour TOUTE l'application (l'annulation native est globale). */
        private val ID = AtomicInteger(0)
        const val DUREE_ANALYSE_MS = 30_000   // sur téléphone : ménager la batterie (web : 30 s aussi)
        const val DUREE_INDICE_MS = 1_500
    }
}
