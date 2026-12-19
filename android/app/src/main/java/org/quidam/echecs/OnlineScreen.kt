// SPDX-License-Identifier: GPL-3.0-or-later
package org.quidam.echecs

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.automirrored.filled.ExitToApp
import androidx.compose.material.icons.automirrored.filled.Login
import androidx.compose.material.icons.filled.Check
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.Computer
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.unit.dp

/**
 * Jeu en ligne : connexion puis salon. La partie elle-même s'affiche dans le même écran que
 * la partie contre l'ordinateur ([EcranPartieEnLigne]), comme dans la version Dames.
 *
 * L'écran ne lit qu'un [EtatEnLigne] — un instantané — et ne s'adresse jamais au client en
 * ligne directement. Voir [OnlineViewModel] pour la raison.
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun EcranEnLigne(vm: OnlineViewModel, s: S, onQuitter: () -> Unit, onReglages: () -> Unit, onSoloEnAttendant: () -> Unit) {
    val etat = vm.etat
    Scaffold(
        topBar = {
            TopAppBar(
                title = { Text(s.online) },
                navigationIcon = {
                    IconButton(onClick = onQuitter, modifier = Modifier.anneauFocus(CircleShape)) { Icon(Icons.AutoMirrored.Filled.ArrowBack, contentDescription = s.backToSolo) }
                },
                actions = {
                    IconButton(onClick = onReglages, modifier = Modifier.anneauFocus(CircleShape)) { Icon(Icons.Default.Settings, contentDescription = s.settings) }
                },
            )
        }
    ) { marges ->
        Column(
            Modifier.fillMaxSize().background(MaterialTheme.colorScheme.background).padding(marges).padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            if (!etat.connecte) Connexion(vm, s) else Salon(vm, s, Modifier.weight(1f))
            if (etat.message.isNotEmpty()) {
                Text(etat.message, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
            }
            // Mêmes boutons que l'écran de jeu : deux par ligne, icône au-dessus du libellé
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                if (etat.connecte) {
                    // On reste inscrit : un défi reçu s'affichera par-dessus la partie solo
                    BoutonAction(Modifier.weight(1f), s.soloMeanwhileShort, { Icon(Icons.Default.Computer, null) }, onSoloEnAttendant)
                    BoutonAction(Modifier.weight(1f), s.leaveLobby, { Icon(Icons.AutoMirrored.Filled.ExitToApp, null) }, onQuitter)
                } else {
                    BoutonAction(Modifier.weight(1f), s.connect, { Icon(Icons.AutoMirrored.Filled.Login, null) },
                                 vm::seConnecter, enabled = vm.pseudoSaisi.isNotBlank())
                    BoutonAction(Modifier.weight(1f), s.backShort, { Icon(Icons.AutoMirrored.Filled.ArrowBack, null) }, onQuitter)
                }
            }
        }
    }

    // Abandon confirmé : la boîte s'affiche au salon, où l'on est déjà revenu
    vm.dialogueFin?.let { DialogueFinEnLigne(it, etat.adversaire.ifEmpty { s.opponent }, s, vm) }
}

@Composable
private fun Connexion(vm: OnlineViewModel, s: S) {
    OutlinedTextField(
        value = vm.pseudoSaisi,
        onValueChange = vm::definirPseudo,
        label = { Text(s.yourNickname) },
        singleLine = true,
        keyboardOptions = KeyboardOptions(imeAction = ImeAction.Go),
        keyboardActions = KeyboardActions(onGo = { vm.seConnecter() }),
        modifier = Modifier.fillMaxWidth(),
    )
    // Champ serveur prérempli avec l'adresse habituelle : qui héberge son propre api.php
    // n'a rien à recompiler.
    OutlinedTextField(
        value = vm.serveurSaisi,
        onValueChange = vm::definirServeur,
        label = { Text(s.serverAddress) },
        singleLine = true,
        supportingText = { Text(s.serverDefaultNote) },
        modifier = Modifier.fillMaxWidth(),
    )
    // « Se connecter » est en bas, à côté de « Retour » (voir EcranEnLigne)
}

@Composable
private fun Salon(vm: OnlineViewModel, s: S, modifier: Modifier) {
    val etat = vm.etat
    Column(modifier, verticalArrangement = Arrangement.spacedBy(12.dp)) {
        Text("${s.connectedAs} : ${etat.pseudo}", style = MaterialTheme.typography.bodyMedium,
             color = MaterialTheme.colorScheme.onSurface.copy(alpha = 0.7f))

        // Un défi reçu passe avant tout le reste
        if (etat.defiDe.isNotEmpty()) {
            Card(colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.primary.copy(alpha = 0.15f))) {
                Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text(s.challengesYou(etat.defiDe), fontWeight = FontWeight.SemiBold)
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        BoutonAction(Modifier.weight(1f), s.accept, { Icon(Icons.Default.Check, null) }, { vm.repondreAuDefi(true) })
                        BoutonAction(Modifier.weight(1f), s.decline, { Icon(Icons.Default.Close, null) }, { vm.repondreAuDefi(false) })
                    }
                }
            }
        }

        if (etat.phase == PhaseEnLigne.DEFI_ENVOYE) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                CircularProgressIndicator(modifier = Modifier.size(18.dp), strokeWidth = 2.dp)
                Text(s.waitingReply, Modifier.weight(1f))
                TextButton(onClick = vm::annulerDefi, modifier = Modifier.anneauFocus(RoundedCornerShape(24.dp))) { Text(s.cancelChallenge, maxLines = 1) }
            }
        }

        Text(s.playersOnline, fontWeight = FontWeight.Bold)
        if (etat.joueurs.isEmpty()) {
            Text(s.noPlayers, style = MaterialTheme.typography.bodySmall,
                 color = MaterialTheme.colorScheme.onSurface.copy(alpha = 0.6f))
        } else {
            LazyColumn(Modifier.fillMaxWidth().weight(1f), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                items(etat.joueurs, key = { it.token }) { joueur ->
                    Card(colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface)) {
                        Row(Modifier.fillMaxWidth().padding(start = 14.dp, end = 6.dp, top = 4.dp, bottom = 4.dp),
                            verticalAlignment = Alignment.CenterVertically) {
                            Text(joueur.pseudo, Modifier.weight(1f))
                            TextButton(onClick = { vm.defier(joueur.token) }, enabled = etat.phase == PhaseEnLigne.LOBBY,
                                       modifier = Modifier.anneauFocus(RoundedCornerShape(24.dp))) {
                                Text(s.challenge, maxLines = 1)
                            }
                        }
                    }
                }
            }
        }
        Spacer(Modifier.height(4.dp))
    }
}
