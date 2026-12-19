// SPDX-License-Identifier: GPL-3.0-or-later
package org.quidam.echecs

/**
 * Accès au client de jeu en ligne de `core/net/online.cpp`, à travers `jni_online.cpp`.
 *
 * **Aucune règle du protocole ici.** Machine à états, format des requêtes, lecture des
 * réponses : tout vient du C++ partagé avec la version Windows et avec le bot. Ce fichier ne
 * fait que déclarer les fonctions natives et mettre en forme l'instantané.
 *
 * Toutes ces fonctions sont **bloquantes** — elles font un aller-retour HTTP — et prennent un
 * mutex distinct de celui du moteur, pour qu'un sondage n'attende jamais derrière une
 * recherche. À n'appeler que depuis `Dispatchers.IO`.
 */
object OnlineEngine {

    init { System.loadLibrary("echecs") }

    private external fun nativeOnlineStart(url: String)
    private external fun nativeOnlineConnect(pseudo: String): Boolean
    private external fun nativeOnlinePoll(): Boolean
    private external fun nativeOnlineRefreshGame(): Boolean
    private external fun nativeOnlineChallenge(token: String): Boolean
    private external fun nativeOnlineCancelChallenge(): Boolean
    private external fun nativeOnlineRespond(id: Int, accepter: Boolean): Boolean
    private external fun nativeOnlineDestinations(from: Int): IntArray
    private external fun nativeOnlineIsPromotion(de: Int, vers: Int): Boolean
    private external fun nativeOnlinePlay(de: Int, vers: Int, promo: Int): Boolean
    private external fun nativeOnlinePreview(de: Int, vers: Int, promo: Int): String
    private external fun nativeOnlineClaimDraw(): Boolean
    private external fun nativeOnlineLeaveGame(): Boolean
    private external fun nativeOnlineDisconnect()
    private external fun nativeOnlineSnapshot(): Array<String>

    fun demarrer(url: String) = nativeOnlineStart(url)
    fun seConnecter(pseudo: String): Boolean = nativeOnlineConnect(pseudo)
    fun sonder(): Boolean = nativeOnlinePoll()
    fun rafraichirPartie(): Boolean = nativeOnlineRefreshGame()
    fun defier(token: String): Boolean = nativeOnlineChallenge(token)
    fun annulerDefi(): Boolean = nativeOnlineCancelChallenge()
    fun repondreAuDefi(id: Int, accepter: Boolean): Boolean = nativeOnlineRespond(id, accepter)
    fun destinations(depuis: Int): IntArray = nativeOnlineDestinations(depuis)
    fun estPromotion(de: Int, vers: Int): Boolean = nativeOnlineIsPromotion(de, vers)
    fun jouer(de: Int, vers: Int, promo: Piece?): Boolean =
        nativeOnlinePlay(de, vers, promo?.ordinalMoteur ?: -1)

    /**
     * Position telle qu'elle **serait** après ce coup, sans rien envoyer au serveur.
     *
     * Permet d'afficher le coup aussitôt joué, sans attendre l'aller-retour réseau. Rend une
     * chaîne vide si le coup n'est pas légal dans la position courante.
     */
    fun apercu(de: Int, vers: Int, promo: Piece?): String =
        nativeOnlinePreview(de, vers, promo?.ordinalMoteur ?: -1)
    fun reclamerNulle(): Boolean = nativeOnlineClaimDraw()
    fun quitterLaPartie(): Boolean = nativeOnlineLeaveGame()
    fun seDeconnecter() = nativeOnlineDisconnect()

    /**
     * Instantané complet, lu en **un** appel.
     *
     * Le C++ le construit sous un seul verrou : dix-huit champs fixes, puis la liste des
     * joueurs par paires (jeton, pseudonyme). Quinze accesseurs séparés donneraient une image
     * incohérente, l'état pouvant changer entre deux lectures — c'est la même discipline que
     * `InstantaneReseau` sous Windows.
     *
     * Les positions doivent rester d'accord avec `jni_online.cpp` : tout nouveau champ
     * s'ajoute **à la fin** des champs fixes, jamais au milieu.
     */
    fun instantane(): EtatEnLigne {
        val c = nativeOnlineSnapshot()
        if (c.size < NB_CHAMPS) return EtatEnLigne()

        val joueurs = ArrayList<JoueurEnLigne>()
        var i = NB_CHAMPS
        while (i + 1 < c.size) {
            joueurs.add(JoueurEnLigne(token = c[i], pseudo = c[i + 1]))
            i += 2
        }

        return EtatEnLigne(
            phase = PhaseEnLigne.entries.getOrElse(c[PHASE].toIntOrNull() ?: 0) {
                PhaseEnLigne.DECONNECTE
            },
            pseudo = c[PSEUDO],
            message = c[MESSAGE],
            idPartie = c[ID_PARTIE].toIntOrNull() ?: 0,
            partieValide = c[PARTIE_VALIDE] == "1",
            jeSuisBlanc = c[JE_SUIS_BLANC] == "1",
            aMonTour = c[A_MON_TOUR] == "1",
            nulleReclamable = c[NULLE_RECLAMABLE] == "1",
            adversaire = c[ADVERSAIRE],
            fen = c[FEN],
            issue = Issue.entries.getOrElse(c[ISSUE].toIntOrNull() ?: 0) { Issue.AUCUNE },
            idDefi = c[ID_DEFI].toIntOrNull() ?: 0,
            defiDe = c[DEFI_DE],
            plateau = c[PLATEAU].ifEmpty { ".".repeat(64) },
            caseEchec = c[CASE_ECHEC].toIntOrNull() ?: -1,
            causeFin = CauseFin.entries.getOrElse(c[CAUSE_FIN].toIntOrNull() ?: 0) {
                CauseFin.AUCUNE
            },
            dernierCoup = Coup.depuisCode(c[DERNIER_COUP].toIntOrNull() ?: -1),
            notations = c[NOTATIONS].split(' ').filter { it.isNotEmpty() },
            joueurs = joueurs,
        )
    }

    private const val PHASE = 0
    private const val PSEUDO = 1
    private const val MESSAGE = 2
    private const val ID_PARTIE = 3
    private const val PARTIE_VALIDE = 4
    private const val JE_SUIS_BLANC = 5
    private const val A_MON_TOUR = 6
    private const val NULLE_RECLAMABLE = 7
    private const val ADVERSAIRE = 8
    private const val FEN = 9
    private const val ISSUE = 10
    private const val ID_DEFI = 11
    private const val DEFI_DE = 12
    private const val PLATEAU = 13
    private const val CASE_ECHEC = 14
    private const val CAUSE_FIN = 15
    private const val DERNIER_COUP = 16
    private const val NOTATIONS = 17
    private const val NB_CHAMPS = 18
}

/** Doit suivre l'ordre de `enum class Phase` dans `core/net/online.h`. */
enum class PhaseEnLigne { DECONNECTE, LOBBY, DEFI_ENVOYE, EN_PARTIE, PARTIE_FINIE }

/** Doit suivre l'ordre de `enum class Issue` dans `core/net/online.h`. */
enum class Issue { AUCUNE, VICTOIRE_P1, VICTOIRE_P2, NULLE, ABANDONNEE }

/**
 * Comment la partie s'est terminée, déduit de la position **par le C++**.
 *
 * Le serveur ne transmet que le vainqueur, jamais la cause : « Échec et mat » doit donc être
 * reconnu sur le damier. Le camp vainqueur est déterminé côté natif et non ici, parce que le
 * drapeau « à mon tour » du serveur retombe à faux pour les deux joueurs une fois la partie
 * finie — s'y fier annoncerait le mauvais vainqueur.
 *
 * Doit suivre l'ordre utilisé par `jni_online.cpp`.
 */
enum class CauseFin { AUCUNE, MAT_BLANCS_GAGNENT, MAT_NOIRS_GAGNENT, PAT }

data class JoueurEnLigne(val token: String, val pseudo: String)

/** Copie figée de l'état du client en ligne. L'interface ne lit jamais autre chose. */
data class EtatEnLigne(
    val phase: PhaseEnLigne = PhaseEnLigne.DECONNECTE,
    val pseudo: String = "",
    val message: String = "",
    val idPartie: Int = 0,
    val partieValide: Boolean = false,
    val jeSuisBlanc: Boolean = true,
    val aMonTour: Boolean = false,
    val nulleReclamable: Boolean = false,
    val adversaire: String = "",
    val fen: String = "",
    val issue: Issue = Issue.AUCUNE,
    val idDefi: Int = 0,
    val defiDe: String = "",
    val plateau: String = ".".repeat(64),
    val caseEchec: Int = -1,
    val causeFin: CauseFin = CauseFin.AUCUNE,
    /** Dernier coup et notation des coups, reconstruits par le C++ (deduireCoups). */
    val dernierCoup: Coup? = null,
    val notations: List<String> = emptyList(),
    val joueurs: List<JoueurEnLigne> = emptyList(),
) {
    val enPartie: Boolean
        get() = phase == PhaseEnLigne.EN_PARTIE || phase == PhaseEnLigne.PARTIE_FINIE
    val connecte: Boolean get() = phase != PhaseEnLigne.DECONNECTE
}
