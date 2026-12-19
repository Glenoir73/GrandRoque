// SPDX-License-Identifier: GPL-3.0-or-later
package org.quidam.echecs

import android.app.Application
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * Tout ce que l'écran a besoin de connaître, à un instant donné.
 *
 * C'est un **instantané** : une copie figée de l'état du moteur, pas une vue dessus. Voir
 * [GameViewModel] pour la raison, qui n'est pas cosmétique.
 */
data class EtatPartie(
    val plateau: String = ".".repeat(64),
    val fen: String = "",
    val joueurEstBlanc: Boolean = true,
    val auJoueur: Boolean = true,
    val selection: Int? = null,
    val destinations: List<Int> = emptyList(),
    val dernierCoup: Coup? = null,
    val caseEchec: Int = -1,
    val reflechit: Boolean = false,
    val fin: EtatFin = EtatFin.EN_COURS,
    val notations: List<String> = emptyList(),
    val peutAnnuler: Boolean = false,
    /** Couple (départ, arrivée) en attente du choix de la pièce de promotion, ou `null`. */
    val promotion: Pair<Int, Int>? = null,
    /** Indice demandé (affiché en bleu jusqu'au coup suivant). */
    val indice: Coup? = null,
    val indiceNotation: String = "",
    val chercheIndice: Boolean = false,
    /** Choisir une pièce masque le meilleur coup jusqu'au coup suivant (une indication à la fois). */
    val meilleurMasque: Boolean = false,
) {
    val terminee: Boolean get() = fin != EtatFin.EN_COURS
    val partieCommencee: Boolean get() = notations.isNotEmpty() && !terminee
}

/**
 * Pilote la partie contre l'ordinateur et tient l'écran à jour.
 *
 * ### Pourquoi un instantané plutôt qu'un accès direct au moteur
 *
 * Les fonctions du pont JNI prennent un mutex, que le coup de l'ordinateur détient pendant
 * toute sa recherche. L'interface ne lit donc **jamais** le moteur : elle lit [etat], une copie
 * rafraîchie après chaque opération, toujours depuis un thread de travail.
 */
class GameViewModel(application: Application) : AndroidViewModel(application) {

    private val depot = DepotReglages(application)

    var reglages by mutableStateOf(depot.lire())
        private set

    var etat by mutableStateOf(EtatPartie())
        private set

    val analyse = AnalyseMoteur(viewModelScope)

    /** Faux pendant le jeu en ligne : la partie solo n'est alors pas analysée. */
    var actif = true

    /** Une recherche rendue caduque (nouvelle partie, annulation) ne doit rien rafraîchir. */
    private var generation = 0

    // ChessEngine.init() a déjà été appelé par MainActivity, avant le premier affichage.
    init {
        viewModelScope.launch {
            withContext(Dispatchers.Default) { ChessEngine.definirNiveau(reglages.niveau) }
            nouvellePartie(reglages.joueurBlanc)
        }
    }

    // ===== Réglages =====

    fun modifierReglages(f: (Reglages) -> Reglages) {
        val avant = reglages
        val apres = f(avant)
        if (apres == avant) return
        reglages = apres
        depot.ecrire(apres)
        viewModelScope.launch {
            withContext(Dispatchers.Default) {
                if (apres.niveau != avant.niveau) ChessEngine.definirNiveau(apres.niveau)
                if (apres.langue != avant.langue) ChessEngine.definirLangue(apres.langue.versMoteur())
            }
            majAnalyse()
        }
    }

    // ===== Actions de l'utilisateur =====

    fun nouvellePartie(joueurBlanc: Boolean = etat.joueurEstBlanc) {
        if (joueurBlanc != reglages.joueurBlanc) {
            reglages = reglages.copy(joueurBlanc = joueurBlanc)
            depot.ecrire(reglages)
        }
        agir { ChessEngine.nouvellePartie(joueurBlanc) }
    }

    fun changerDeCamp() = nouvellePartie(!etat.joueurEstBlanc)

    fun annuler() = agir { ChessEngine.annuler() }

    /** Tape sur une case : sélectionne une pièce, joue un coup, ou joue le coup bleu. */
    fun toucherCase(sq: Int) {
        val e = etat
        if (e.reflechit || e.terminee || e.promotion != null || !e.auJoueur) return

        val piece = e.plateau[sq]
        val aMoi = piece != '.' && piece.isUpperCase() == e.joueurEstBlanc

        // Sans sélection : toucher l'arrivée du coup bleu (indice ou meilleur coup) le joue,
        // comme sous Windows, Linux et sur le web.
        if (e.selection == null && !aMoi) {
            val bleu = coupMontre()
            if (bleu != null && bleu.vers == sq) {
                viewModelScope.launch { jouerPuisRepondre(bleu.de, bleu.vers, bleu.promotion) }
                return
            }
        }

        val depart = e.selection
        if (depart != null && sq in e.destinations) {
            viewModelScope.launch {
                if (withContext(Dispatchers.Default) { ChessEngine.estPromotion(depart, sq) }) {
                    if (reglages.promotionAuto) jouerPuisRepondre(depart, sq, Piece.DAME)
                    else etat = etat.copy(promotion = depart to sq)
                } else {
                    jouerPuisRepondre(depart, sq, null)
                }
            }
            return
        }

        if (aMoi && sq != depart) {
            viewModelScope.launch {
                val dest = withContext(Dispatchers.Default) { ChessEngine.destinations(sq).toList() }
                etat = if (dest.isEmpty()) etat.copy(selection = null, destinations = emptyList())
                       else etat.copy(selection = sq, destinations = dest, indice = null, meilleurMasque = true)
            }
        } else {
            etat = etat.copy(selection = null, destinations = emptyList())
        }
    }

    /** Touche Retour de la télécommande : abandonner la pièce choisie. */
    fun deselectionner() {
        etat = etat.copy(selection = null, destinations = emptyList())
    }

    fun choisirPromotion(piece: Piece) {
        val (de, vers) = etat.promotion ?: return
        etat = etat.copy(promotion = null)
        viewModelScope.launch { jouerPuisRepondre(de, vers, piece) }
    }

    fun annulerPromotion() {
        etat = etat.copy(promotion = null, selection = null, destinations = emptyList())
    }

    fun demanderIndice() {
        val e = etat
        if (!e.auJoueur || e.terminee || e.reflechit || e.chercheIndice) return
        etat = e.copy(chercheIndice = true)
        viewModelScope.launch {
            val r = analyse.indice(e.fen, "", e.fen.contains(" w "))
            if (etat.fen != e.fen) return@launch
            etat = etat.copy(
                chercheIndice = false, indice = r?.first, indiceNotation = r?.second ?: "",
                selection = null, destinations = emptyList(), meilleurMasque = false,
            )
            majAnalyse()
        }
    }

    /** Coup montré en bleu : indice demandé, sinon meilleur coup de l'analyse (option). */
    fun coupMontre(): Coup? {
        val e = etat
        if (e.selection != null || !e.auJoueur || e.terminee || e.reflechit) return null
        e.indice?.let { return it }
        val a = analyse.etat
        if (!reglages.afficherMeilleur || e.meilleurMasque || a.cle != e.fen) return null
        return a.coup
    }

    // ===== Rouages =====

    private fun agir(action: () -> Unit) {
        generation++
        analyse.arreter()
        ChessEngine.arreter()
        viewModelScope.launch {
            withContext(Dispatchers.Default) { action() }
            rafraichir()
            lancerMoteurSiNecessaire()
        }
    }

    private suspend fun jouerPuisRepondre(de: Int, vers: Int, promo: Piece?) {
        analyse.arreter()
        if (!withContext(Dispatchers.Default) { ChessEngine.jouer(de, vers, promo) }) {
            majAnalyse()
            return
        }
        rafraichir()
        lancerMoteurSiNecessaire()
    }

    private fun lancerMoteurSiNecessaire() {
        val e = etat
        if (e.terminee || e.auJoueur || e.reflechit) return
        val gen = generation
        analyse.arreter()
        etat = e.copy(reflechit = true)
        viewModelScope.launch {
            val debut = System.currentTimeMillis()
            withContext(Dispatchers.Default) { ChessEngine.coupDuMoteur() }
            if (gen != generation) return@launch     // partie relancée entre-temps
            // Durée minimale ressentie : un coup rendu en 20 ms donne l'impression d'un bug.
            val reste = 400 - (System.currentTimeMillis() - debut)
            if (reste > 0) kotlinx.coroutines.delay(reste)
            if (gen != generation) return@launch
            rafraichir()
        }
    }

    /** Relit tout l'état du moteur en une passe, depuis un thread de travail. */
    private suspend fun rafraichir() {
        val avant = etat
        etat = withContext(Dispatchers.Default) {
            EtatPartie(
                plateau = ChessEngine.plateau(),
                fen = ChessEngine.fen(),
                joueurEstBlanc = ChessEngine.joueurEstBlanc(),
                auJoueur = ChessEngine.auJoueur(),
                dernierCoup = ChessEngine.dernierCoup(),
                caseEchec = ChessEngine.caseEchec(),
                fin = ChessEngine.etat(),
                notations = ChessEngine.notations(),
                peutAnnuler = ChessEngine.peutAnnuler(),
            )
        }
        // Un coup de plus que tout à l'heure (le vôtre ou celui de l'ordinateur) : son du coup.
        // Une annulation ou une nouvelle partie raccourcit la liste et reste silencieuse.
        if (reglages.sons && etat.notations.size > avant.notations.size && avant.fen.isNotEmpty())
            Sons.coup(Sons.estPrise(avant.plateau, etat.plateau))
        majAnalyse()
    }

    /** (Re)lance ou arrête l'analyse continue selon la position et les réglages. */
    fun majAnalyse() {
        val e = etat
        val active = actif && (reglages.afficherEval || reglages.afficherMeilleur) &&
                     e.auJoueur && !e.terminee && !e.reflechit && e.fen.isNotEmpty()
        analyse.demander(e.fen, "", e.fen.contains(" w "), active)
    }

    /** Application en arrière-plan : on arrête l'analyse (batterie), on la reprend au retour. */
    fun pause() = analyse.arreter()
    fun reprise() = majAnalyse()

    override fun onCleared() {
        analyse.arreter()
        ChessEngine.arreter()
        super.onCleared()
    }
}
