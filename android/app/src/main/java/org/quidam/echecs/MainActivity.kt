// SPDX-License-Identifier: GPL-3.0-or-later
package org.quidam.echecs

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.BackHandler
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.viewModels
import androidx.compose.foundation.isSystemInDarkTheme
import android.widget.Toast
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.unit.Density

class MainActivity : ComponentActivity() {

    private val vm: GameViewModel by viewModels()
    private val vmEnLigne: OnlineViewModel by viewModels()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()

        // Initialisation du moteur, ici et pas ailleurs : c'est le seul moment où un appel
        // natif sur le fil principal est sans danger, aucune recherche ne pouvant encore
        // détenir le mutex. La langue de la notation suit le réglage de l'application.
        ChessEngine.init(DepotReglages(this).lire().langue.versMoteur())

        val tv = estUneTv(this)
        setContent {
            // Sur une TV : textes 20 % plus grands, pour la lecture à distance
            val d = LocalDensity.current
            CompositionLocalProvider(
                LocalTv provides tv,
                LocalDensity provides if (tv) Density(d.density, d.fontScale * 1.2f) else d,
            ) {
                AppEchecs(vm, vmEnLigne)
            }
        }
    }

    // Application en arrière-plan : l'analyse s'arrête (batterie), elle reprend au retour.
    override fun onStop() {
        super.onStop()
        vm.pause()
        vmEnLigne.pause()
    }

    override fun onStart() {
        super.onStart()
        vm.reprise()
        vmEnLigne.reprise()
    }
}

/** Couleurs de l'application : celles des versions web et Dames (accent bleu). */
@Composable
fun EchecsTheme(nuit: Boolean, content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = if (nuit) darkColorScheme(
            primary = Color(0xFF60A5FA), onPrimary = Color(0xFF0F172A),
            background = Color(0xFF0F172A), surface = Color(0xFF1E293B),
            surfaceVariant = Color(0xFF334155), onSurface = Color(0xFFF1F5F9),
            onBackground = Color(0xFFF1F5F9),
        ) else lightColorScheme(
            primary = Color(0xFF3B82F6), onPrimary = Color.White,
            background = Color(0xFFF1F5F9), surface = Color.White,
            surfaceVariant = Color(0xFFE2E8F0),
        ),
        content = content
    )
}

private enum class Ecran { PARTIE, REGLAGES, EN_LIGNE }

@Composable
private fun AppEchecs(vm: GameViewModel, vmEnLigne: OnlineViewModel) {
    val reglages = vm.reglages
    val nuit = when (reglages.modeTheme) {
        ModeTheme.SYSTEME -> isSystemInDarkTheme()
        ModeTheme.CLAIR -> false
        ModeTheme.SOMBRE -> true
    }
    val s = remember(reglages.langue) { S(reglages.langue) }
    var ecran by rememberSaveable { mutableStateOf(Ecran.PARTIE) }
    // Mode en ligne : il reste actif pendant qu'on ouvre les paramètres.
    var enLigne by rememberSaveable { mutableStateOf(false) }

    // Les réglages (analyse, meilleur coup, promotion) valent aussi pour le jeu en ligne
    LaunchedEffect(reglages) {
        vmEnLigne.reglages = reglages
        vmEnLigne.majAnalyse()
    }

    val quitterEnLigne = {
        vmEnLigne.quitterLeMode()
        enLigne = false
        ecran = Ecran.PARTIE
        vm.actif = true
        vm.majAnalyse()
    }

    val versEnLigne = {
        vmEnLigne.enArrierePlan = false
        vm.actif = false
        vm.pause()
        enLigne = true
        ecran = Ecran.EN_LIGNE
    }
    val contexte = LocalContext.current

    EchecsTheme(nuit) {
        when (ecran) {
            Ecran.REGLAGES -> {
                BackHandler { ecran = if (enLigne) Ecran.EN_LIGNE else Ecran.PARTIE }
                EcranReglages(reglages, s, onRetour = { ecran = if (enLigne) Ecran.EN_LIGNE else Ecran.PARTIE },
                              onModifier = vm::modifierReglages)
            }
            Ecran.EN_LIGNE -> {
                // Pendant une partie, « retour » ne fait rien : quitter se fait par les boutons
                // (abandon confirmé), pas par un geste qui échappe facilement.
                BackHandler {
                    if (vmEnLigne.etat.phase != PhaseEnLigne.EN_PARTIE) quitterEnLigne()
                }
                if (vmEnLigne.etat.enPartie) {
                    EcranPartieEnLigne(vmEnLigne, reglages, s, nuit,
                                       onReglages = { ecran = Ecran.REGLAGES }, onQuitter = quitterEnLigne)
                } else {
                    EcranEnLigne(vmEnLigne, s, onQuitter = quitterEnLigne, onReglages = { ecran = Ecran.REGLAGES },
                                 onSoloEnAttendant = {
                                     // Retour à la partie solo SANS se déconnecter du salon
                                     vmEnLigne.enArrierePlan = true
                                     enLigne = false
                                     ecran = Ecran.PARTIE
                                     vm.actif = true
                                     vm.majAnalyse()
                                     Toast.makeText(contexte, s.inLobbyHint, Toast.LENGTH_LONG).show()
                                 })
                }
            }
            Ecran.PARTIE -> EcranPartieSolo(
                vm, s, nuit,
                onReglages = { ecran = Ecran.REGLAGES },
                onEnLigne = versEnLigne,
                inscritAuSalon = vmEnLigne.enArrierePlan,
            )
        }

        // Inscrit au salon pendant la partie solo (ou ses paramètres) : un défi reçu s'annonce ici.
        val etatSalon = vmEnLigne.etat
        if (vmEnLigne.enArrierePlan && !enLigne) {
            // Partie en ligne lancée (défi accepté) : on y passe
            LaunchedEffect(etatSalon.enPartie) { if (etatSalon.enPartie) versEnLigne() }
            // Connexion perdue : plus rien à attendre
            LaunchedEffect(etatSalon.connecte) { if (!etatSalon.connecte) vmEnLigne.enArrierePlan = false }
            // Défi auquel on vient de répondre : la boîte se ferme tout de suite, sans attendre
            // que le sondage suivant le fasse disparaître de l'instantané.
            var defiRepondu by remember { mutableStateOf(0) }
            val repondre = { accepter: Boolean -> defiRepondu = etatSalon.idDefi; vmEnLigne.repondreAuDefi(accepter) }
            if (etatSalon.idDefi != 0 && etatSalon.idDefi != defiRepondu && etatSalon.defiDe.isNotEmpty() && !etatSalon.enPartie) {
                LaunchedEffect(etatSalon.idDefi) { if (reglages.sons) Sons.coup(true) }
                AlertDialog(
                    // Fermer la boîte sans répondre vaut refus : l'autre joueur n'attend pas pour rien
                    onDismissRequest = { repondre(false) },
                    title = { Text(s.challengeReceived, fontWeight = FontWeight.Bold) },
                    text = { Text(s.challengeInvite(etatSalon.defiDe)) },
                    confirmButton = { TextButton(onClick = { repondre(true) }) { Text(s.accept) } },
                    dismissButton = { TextButton(onClick = { repondre(false) }) { Text(s.decline) } },
                )
            }
        }
    }
}
