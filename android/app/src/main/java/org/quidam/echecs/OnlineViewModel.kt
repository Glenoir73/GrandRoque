// SPDX-License-Identifier: GPL-3.0-or-later
package org.quidam.echecs

import android.app.Application
import android.content.Context
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * Pilote la partie en ligne.
 *
 * ### Un seul sondeur, et l'interface ne lit que l'instantané
 *
 * Même discipline que [GameViewModel] et que `windows/src/reseau.cpp` : une seule coroutine
 * parle au client en ligne, et l'écran lit [etat], une copie Kotlin. Si un composable
 * appelait `OnlineEngine` directement, il attendrait sur le fil principal la fin d'un
 * aller-retour HTTP.
 *
 * ### Cadence adaptative
 *
 * Les mêmes intervalles que la version Windows. Une seconde en attente du coup adverse, où
 * il faut être réactif ; trois quand c'est à nous, puisque rien ne peut changer sauf un
 * abandon ; cinq au repos dans le lobby. Le sondage sert aussi de signe de vie : sans lui,
 * le serveur déclare la session expirée et abandonne la partie.
 */
class OnlineViewModel(application: Application) : AndroidViewModel(application) {

    var etat by mutableStateOf(EtatEnLigne())
        private set

    /** Saisies de l'écran de connexion, mémorisées d'une session à l'autre. */
    var pseudoSaisi by mutableStateOf("")
        private set
    var serveurSaisi by mutableStateOf("")
        private set

    /** Sélection en cours sur le damier, purement locale. */
    var selection by mutableStateOf<Int?>(null)
        private set
    var destinations by mutableStateOf<List<Int>>(emptyList())
        private set
    var promotion by mutableStateOf<Pair<Int, Int>?>(null)
        private set

    /** Non nul quand la boîte de fin de partie doit s'afficher. */
    var dialogueFin by mutableStateOf<FinEnLigne?>(null)
        private set

    /** Analyse pendant votre tour, indice et meilleur coup : comme en solo. */
    val analyse = AnalyseMoteur(viewModelScope)
    var reglages by mutableStateOf(Reglages())
    var indice by mutableStateOf<Coup?>(null)
        private set
    var indiceNotation by mutableStateOf("")
        private set
    var chercheIndice by mutableStateOf(false)
        private set
    /** Choisir une pièce masque le meilleur coup jusqu'au coup suivant. */
    var meilleurMasque by mutableStateOf(false)
        private set
    /** Vrai entre l'envoi de votre coup et sa confirmation : il ne doit pas sonner deux fois. */
    private var sonDejaJoue = false

    /**
     * Position affichée en attendant la réponse du serveur, ou `null`.
     *
     * Sans elle, on ne voyait sa propre pièce bouger qu'au rafraîchissement suivant — souvent
     * en même temps que la réponse de l'adversaire, qui avait eu le temps de jouer. Le coup
     * est donc montré tout de suite, et l'état du serveur reprend la main dès qu'il arrive :
     * c'est lui qui reste l'arbitre, et il corrigerait l'affichage si le coup était refusé.
     */
    var apercu by mutableStateOf<String?>(null)
        private set

    /**
     * Inscrit au salon mais occupé à jouer contre l'ordinateur : le sondage continue, et un
     * défi reçu s'annonce par une boîte par-dessus la partie solo (voir `AppEchecs`).
     */
    var enArrierePlan by mutableStateOf(false)

    private val prefs = application.getSharedPreferences("echecs", Context.MODE_PRIVATE)
    private var boucle: Job? = null
    private var urlActive = ""
    private var idPartieSuivie = 0

    init {
        pseudoSaisi = prefs.getString(CLE_PSEUDO, "") ?: ""
        serveurSaisi = prefs.getString(CLE_SERVEUR, null) ?: SERVEUR_PAR_DEFAUT
    }

    fun definirPseudo(v: String) { pseudoSaisi = v.take(20) }
    fun definirServeur(v: String) { serveurSaisi = v }

    // ===== Connexion =====

    fun seConnecter() {
        val pseudo = pseudoSaisi.trim()
        if (pseudo.isEmpty()) return
        val url = normaliserServeur(serveurSaisi)
        serveurSaisi = url
        prefs.edit().putString(CLE_PSEUDO, pseudo).putString(CLE_SERVEUR, url).apply()

        viewModelScope.launch {
            withContext(Dispatchers.IO) {
                // Recréer le client quand l'adresse change : l'URL est figée à sa
                // construction, côté C++.
                if (url != urlActive) {
                    OnlineEngine.demarrer(url)
                    urlActive = url
                }
                OnlineEngine.seConnecter(pseudo)
            }
            relire()
            demarrerBoucle()
        }
    }

    /**
     * Deux retouches seulement, celles qui évitent un échec incompréhensible : un champ vide
     * retrouve l'adresse habituelle, et une adresse sans schéma se voit préfixer `https://`.
     * Au-delà rien n'est deviné — une adresse fautive se signale par le message du serveur.
     */
    private fun normaliserServeur(saisi: String): String {
        val net = saisi.trim()
        if (net.isEmpty()) return SERVEUR_PAR_DEFAUT
        if (net.startsWith("http://") || net.startsWith("https://")) return net
        return "https://$net"
    }

    fun quitterLeMode() {
        enArrierePlan = false
        boucle?.cancel()
        boucle = null
        analyse.arreter()
        viewModelScope.launch {
            withContext(Dispatchers.IO) {
                if (etat.enPartie) OnlineEngine.quitterLaPartie()
                OnlineEngine.seDeconnecter()
            }
            reinitialiser()
        }
    }

    // ===== Lobby =====

    fun defier(token: String) = agir { OnlineEngine.defier(token) }
    fun annulerDefi() = agir { OnlineEngine.annulerDefi() }
    fun repondreAuDefi(accepter: Boolean) {
        val id = etat.idDefi
        if (id != 0) agir { OnlineEngine.repondreAuDefi(id, accepter) }
    }

    // ===== Partie =====

    fun reclamerNulle() = agir { OnlineEngine.reclamerNulle() }

    /** Abandon : le serveur n'a pas d'autre moyen que de quitter la partie (l'adversaire gagne). */
    fun abandonner() {
        analyse.arreter()
        viewModelScope.launch {
            withContext(Dispatchers.IO) { OnlineEngine.quitterLaPartie() }
            relire()
            dialogueFin = FinEnLigne.ABANDON
        }
    }

    fun fermerDialogueFin() { dialogueFin = null }

    fun retourAuLobby() {
        dialogueFin = null
        idPartieSuivie = 0
        analyse.arreter()
        agir { OnlineEngine.quitterLaPartie() }
    }

    fun demanderIndice() {
        val e = etat
        if (!monTour(e) || chercheIndice || apercu != null) return
        chercheIndice = true
        viewModelScope.launch {
            val r = analyse.indice(e.fen, e.fen, e.fen.contains(" w "))
            chercheIndice = false
            if (etat.fen != e.fen) return@launch
            indice = r?.first
            indiceNotation = r?.second ?: ""
            selection = null
            destinations = emptyList()
            meilleurMasque = false
            majAnalyse()
        }
    }

    /** Coup montré en bleu : indice demandé, sinon meilleur coup de l'analyse (option). */
    fun coupMontre(): Coup? {
        val e = etat
        if (selection != null || !monTour(e) || apercu != null) return null
        indice?.let { return it }
        val a = analyse.etat
        if (!reglages.afficherMeilleur || meilleurMasque || a.cle != e.fen) return null
        return a.coup
    }

    private fun monTour(e: EtatEnLigne) = e.phase == PhaseEnLigne.EN_PARTIE && e.partieValide && e.aMonTour

    /** (Re)lance ou arrête l'analyse continue selon la position et les réglages. */
    fun majAnalyse() {
        val e = etat
        val active = (reglages.afficherEval || reglages.afficherMeilleur) && monTour(e) &&
                     apercu == null && e.fen.isNotEmpty()
        analyse.demander(e.fen, e.fen, e.fen.contains(" w "), active)
    }

    fun toucherCase(sq: Int) {
        val e = etat
        // apercu non nul = un coup est deja parti vers le serveur. Sans cette garde, on
        // pourrait en jouer un second sur une position qui n'existe pas encore.
        if (!e.enPartie || !e.aMonTour || promotion != null || dialogueFin != null) return
        if (apercu != null) return

        val piece = e.plateau[sq]
        val aMoi = piece != '.' && piece.isUpperCase() == e.jeSuisBlanc

        // Sans sélection : toucher l'arrivée du coup bleu le joue (comme les autres versions).
        // Le coup est copié avant tout envoi : il ne dépend plus de l'analyse qui l'a produit.
        if (selection == null && !aMoi) {
            val bleu = coupMontre()
            if (bleu != null && bleu.vers == sq) {
                val coup = bleu.copy()
                viewModelScope.launch { jouer(coup.de, coup.vers, coup.promotion) }
                return
            }
        }

        val depart = selection
        if (depart != null && sq in destinations) {
            viewModelScope.launch {
                val promo = withContext(Dispatchers.IO) { OnlineEngine.estPromotion(depart, sq) }
                if (promo) {
                    if (reglages.promotionAuto) jouer(depart, sq, Piece.DAME) else promotion = depart to sq
                } else {
                    jouer(depart, sq, null)
                }
            }
            return
        }

        // Le joueur ne peut déplacer que ses propres pièces : la casse du caractère suffit,
        // sans appel natif ni aller-retour réseau.
        if (aMoi && sq != depart) {
            viewModelScope.launch {
                val dest = withContext(Dispatchers.IO) { OnlineEngine.destinations(sq).toList() }
                if (dest.isEmpty()) {
                    selection = null
                    destinations = emptyList()
                } else {
                    selection = sq
                    destinations = dest
                    indice = null
                    meilleurMasque = true
                }
            }
        } else {
            selection = null
            destinations = emptyList()
        }
    }

    /** Touche Retour de la télécommande : abandonner la pièce choisie. */
    fun deselectionner() {
        selection = null
        destinations = emptyList()
    }

    fun choisirPromotion(piece: Piece) {
        val (de, vers) = promotion ?: return
        promotion = null
        viewModelScope.launch { jouer(de, vers, piece) }
    }

    fun annulerPromotion() {
        promotion = null
        selection = null
        destinations = emptyList()
    }

    private suspend fun jouer(de: Int, vers: Int, promo: Piece?) {
        selection = null
        destinations = emptyList()
        indice = null
        analyse.arreter()
        // Le coup s'affiche aussitôt (aperçu) : il sonne aussitôt, sans attendre le serveur.
        if (reglages.sons) {
            val p = etat.plateau
            Sons.coup(p[vers] != '.' || (p[de].lowercaseChar() == 'p' && de % 8 != vers % 8))
            sonDejaJoue = true
        }

        // 1. Montrer le coup TOUT DE SUITE, avant même d'écrire sur le réseau.
        val vue = withContext(Dispatchers.IO) { OnlineEngine.apercu(de, vers, promo) }
        if (vue.length == 64) apercu = vue

        // 2. L'envoyer, puis relire aussitôt l'état : le serveur vient d'appliquer le coup,
        //    inutile d'attendre le sondage suivant pour que le damier soit à jour. C'est ce
        //    que fait aussi windows/src/reseau.cpp.
        withContext(Dispatchers.IO) {
            if (OnlineEngine.jouer(de, vers, promo)) OnlineEngine.rafraichirPartie()
        }
        relire()

        // 3. Rendre la main à l'état du serveur, qui fait foi — y compris pour défaire
        //    l'aperçu si le coup a été refusé.
        apercu = null
        sonDejaJoue = false      // coup confirmé ou refusé : le prochain coup reçu doit sonner
        majAnalyse()
    }

    // ===== Rouages =====

    private fun agir(action: () -> Unit) {
        viewModelScope.launch {
            withContext(Dispatchers.IO) { action() }
            relire()
        }
    }

    private fun demarrerBoucle() {
        if (boucle?.isActive == true) return
        boucle = viewModelScope.launch {
            while (isActive) {
                // Sonder D'ABORD puis attendre : la liste des joueurs s'affiche dès la
                // connexion au lieu d'arriver au premier tour de boucle.
                withContext(Dispatchers.IO) {
                    // En partie, les deux : game_state donne la position, poll sert de signe
                    // de vie. Sans ce dernier, le serveur finirait par déclarer la session
                    // expirée et la partie abandonnée.
                    if (etat.enPartie) OnlineEngine.rafraichirPartie()
                    OnlineEngine.sonder()
                }
                relire()
                val e = etat
                // Mêmes rythmes que Windows et Linux (core/net/reseau.cpp)
                val attente = when {
                    !e.connecte -> 2000L
                    e.phase == PhaseEnLigne.EN_PARTIE -> if (e.aMonTour) 3000L else 1000L
                    e.phase == PhaseEnLigne.PARTIE_FINIE -> 3000L
                    else -> 2000L               // salon, défi envoyé, salon en arrière-plan
                }
                delay(attente)
            }
        }
    }

    /** Recopie l'instantané du C++ et en tire les conséquences d'interface. */
    private suspend fun relire() {
        val nouveau = withContext(Dispatchers.IO) { OnlineEngine.instantane() }
        val ancien = etat

        // Changement de partie : effacer ce qui appartenait à la précédente, sans quoi une
        // sélection ou un surlignage survivrait d'une partie à l'autre.
        if (nouveau.idPartie != idPartieSuivie) {
            idPartieSuivie = nouveau.idPartie
            selection = null
            destinations = emptyList()
            promotion = null
            dialogueFin = null
            apercu = null
        }

        // Fin de partie : une boîte de résultat, comme en solo (l'écran l'ouvre après un court
        // délai pour laisser voir le dernier coup). À la TRANSITION seulement : sinon la
        // refermer la rouvrirait au sondage suivant.
        if (ancien.issue == Issue.AUCUNE && nouveau.issue != Issue.AUCUNE && dialogueFin == null &&
            nouveau.idPartie == ancien.idPartie && nouveau.idPartie != 0) {
            dialogueFin = when (nouveau.issue) {
                Issue.ABANDONNEE -> FinEnLigne.ADVERSAIRE_PARTI
                Issue.NULLE -> if (nouveau.causeFin == CauseFin.PAT) FinEnLigne.PAT else FinEnLigne.NULLE
                Issue.VICTOIRE_P1 -> if (nouveau.jeSuisBlanc) FinEnLigne.VICTOIRE else FinEnLigne.DEFAITE
                Issue.VICTOIRE_P2 -> if (nouveau.jeSuisBlanc) FinEnLigne.DEFAITE else FinEnLigne.VICTOIRE
                Issue.AUCUNE -> null
            }
        }
        // Nouvelle position : l'indice et le masquage du meilleur coup ne valent plus.
        if (nouveau.fen != ancien.fen) {
            indice = null
            meilleurMasque = false
        }
        // Son du coup : le vôtre a déjà sonné à l'envoi (sonDejaJoue), celui de l'adversaire
        // sonne à son arrivée. Seulement au fil d'une même partie.
        if (nouveau.idPartie == ancien.idPartie && nouveau.idPartie != 0 &&
            nouveau.notations.size > ancien.notations.size) {
            if (sonDejaJoue) sonDejaJoue = false
            else if (reglages.sons) Sons.coup(Sons.estPrise(ancien.plateau, nouveau.plateau))
        }
        etat = nouveau
        majAnalyse()
    }

    private fun reinitialiser() {
        analyse.arreter()
        indice = null
        meilleurMasque = false
        etat = EtatEnLigne()
        apercu = null
        selection = null
        destinations = emptyList()
        promotion = null
        dialogueFin = null
        idPartieSuivie = 0
    }

    override fun onCleared() {
        // Libérer la session plutôt que d'attendre son expiration : sans cela le joueur
        // resterait affiché dans le lobby, et une partie en cours traînerait jusqu'au délai
        // du serveur avant d'être déclarée abandonnée.
        boucle?.cancel()
        analyse.arreter()
        Thread {
            runCatching {
                if (etat.enPartie) OnlineEngine.quitterLaPartie()
                OnlineEngine.seDeconnecter()
            }
        }.start()
        super.onCleared()
    }

    fun pause() = analyse.arreter()
    fun reprise() = majAnalyse()

    private companion object {
        const val CLE_PSEUDO = "pseudo"
        const val CLE_SERVEUR = "serveur"
        // Le même serveur que les versions web et Windows : les joueurs des trois versions
        // partagent donc un seul lobby et peuvent se défier entre eux. Adresse fixée par
        // echecs.serveur dans android/local.properties (hors de Git) ; exemple sinon.
        val SERVEUR_PAR_DEFAUT: String = BuildConfig.SERVEUR_PAR_DEFAUT
    }
}

/** Fin d'une partie en ligne, telle que l'annonce la boîte de résultat. */
enum class FinEnLigne { VICTOIRE, DEFAITE, PAT, NULLE, ADVERSAIRE_PARTI, ABANDON }
