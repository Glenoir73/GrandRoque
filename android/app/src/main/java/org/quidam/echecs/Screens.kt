// SPDX-License-Identifier: GPL-3.0-or-later
package org.quidam.echecs

import android.os.SystemClock
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.automirrored.filled.ExitToApp
import androidx.compose.material.icons.automirrored.filled.Undo
import androidx.compose.material.icons.filled.DragHandle
import androidx.compose.material.icons.filled.Flag
import androidx.compose.material.icons.filled.History
import androidx.compose.material.icons.filled.Lightbulb
import androidx.compose.material.icons.filled.Public
import androidx.compose.material.icons.filled.Refresh
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material.icons.filled.SwapVert
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.focus.FocusRequester
import androidx.activity.compose.BackHandler
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import kotlinx.coroutines.delay
import kotlin.math.abs
import kotlin.math.tanh

// ============================================================================================
// Partie contre l'ordinateur
// ============================================================================================

@Composable
fun EcranPartieSolo(vm: GameViewModel, s: S, nuit: Boolean, onReglages: () -> Unit, onEnLigne: () -> Unit,
                    inscritAuSalon: Boolean = false) {
    val e = vm.etat
    val r = vm.reglages
    var confirmerNouvelle by remember { mutableStateOf(false) }
    var confirmerCouleur by remember { mutableStateOf(false) }
    var montrerResultat by remember { mutableStateOf(false) }
    // Boîte de résultat après un court délai, pour laisser voir le dernier coup
    LaunchedEffect(e.fin) {
        if (e.terminee) { delay(700); montrerResultat = true } else montrerResultat = false
    }

    val statut = when {
        e.terminee -> when (e.fin) {
            EtatFin.MAT_BLANCS_GAGNENT, EtatFin.MAT_NOIRS_GAGNENT ->
                if ((e.fin == EtatFin.MAT_BLANCS_GAGNENT) == e.joueurEstBlanc) s.victory else s.defeat
            else -> s.draw
        }
        e.reflechit -> s.aiThinking
        e.chercheIndice -> s.searchingHint
        e.indice != null && e.auJoueur -> "${s.hint} : ${e.indiceNotation}"
        e.auJoueur && e.caseEchec >= 0 -> s.checkYourTurn
        e.auJoueur -> s.yourTurn
        else -> s.aiThinking
    }
    val traitBlanc = e.fen.contains(" w ")
    // Retour (télécommande) avec une pièce choisie : on la repose, on ne quitte pas l'écran
    BackHandler(enabled = e.selection != null) { vm.deselectionner() }

    EcranJeu(
        titre = "${s.appTitle} · ${s.levelNames[r.niveau.ordinal]}",
        s = s, reglages = r,
        vue = VueDamier(
            plateau = e.plateau, blancEnBas = e.joueurEstBlanc, selection = e.selection,
            destinations = e.destinations, dernierCoup = e.dernierCoup, caseEchec = e.caseEchec,
            bleu = vm.coupMontre(), coordonnees = r.coordonnees, theme = ThemesDamier[r.themeDamier], nuit = nuit,
        ),
        onCase = vm::toucherCase,
        statut = statut, alerte = e.caseEchec >= 0 && e.auJoueur && !e.terminee,
        moiBlanc = e.joueurEstBlanc, nomAdversaire = s.ai,
        traitAMoi = !e.terminee && traitBlanc == e.joueurEstBlanc, partieFinie = e.terminee,
        reflechit = e.reflechit,
        analyse = vm.analyse.etat, cle = e.fen, monTour = e.auJoueur && !e.terminee && !e.reflechit,
        notations = e.notations,
        icones = {
            IconButton(onClick = { if (e.partieCommencee) confirmerCouleur = true else vm.changerDeCamp() }, modifier = Modifier.anneauFocus(CircleShape)) {
                Icon(Icons.Default.SwapVert, contentDescription = s.flip)
            }
            IconButton(onClick = onEnLigne, modifier = Modifier.anneauFocus(CircleShape)) {
                // Globe en couleur d'accent : inscrit au salon en ligne pendant la partie solo
                Icon(Icons.Default.Public, contentDescription = s.online,
                     tint = if (inscritAuSalon) MaterialTheme.colorScheme.primary else LocalContentColor.current)
            }
            IconButton(onClick = onReglages, modifier = Modifier.anneauFocus(CircleShape)) { Icon(Icons.Default.Settings, contentDescription = s.settings) }
        },
        boutons = {
            BoutonAction(Modifier.weight(1f), s.newGame, { Icon(Icons.Default.Refresh, null) },
                         { if (e.partieCommencee) confirmerNouvelle = true else vm.nouvellePartie() })
            BoutonAction(Modifier.weight(1f), s.undo, { Icon(Icons.AutoMirrored.Filled.Undo, null) },
                         vm::annuler, enabled = e.peutAnnuler && !e.reflechit)
            BoutonAction(Modifier.weight(1f), s.hint, { Icon(Icons.Default.Lightbulb, null) },
                         vm::demanderIndice, enabled = e.auJoueur && !e.terminee && !e.reflechit && !e.chercheIndice)
        },
    )

    if (e.promotion != null) {
        DialoguePromotion(s, e.joueurEstBlanc, onChoix = vm::choisirPromotion, onAnnuler = vm::annulerPromotion)
    }
    if (confirmerNouvelle) Confirmation(s.newGame, s.confirmNewGame, s, { vm.nouvellePartie() }) { confirmerNouvelle = false }
    if (confirmerCouleur) Confirmation(s.flip, s.confirmFlip, s, { vm.changerDeCamp() }) { confirmerCouleur = false }
    if (montrerResultat && e.terminee) {
        val gagne = (e.fin == EtatFin.MAT_BLANCS_GAGNENT) == e.joueurEstBlanc
        val (titre, texte) = when (e.fin) {
            EtatFin.MAT_BLANCS_GAGNENT, EtatFin.MAT_NOIRS_GAGNENT ->
                if (gagne) s.victory to s.mateWon else s.defeat to s.mateLostAi
            EtatFin.PAT -> s.draw to s.drawStalemate
            EtatFin.NULLE_REPETITION -> s.draw to s.drawRepetition
            EtatFin.NULLE_CINQUANTE -> s.draw to s.draw50
            else -> s.draw to s.drawMaterial
        }
        AlertDialog(
            onDismissRequest = { montrerResultat = false },
            title = { Text(titre, fontWeight = FontWeight.Bold) },
            text = { Text(texte) },
            confirmButton = { TextButton(onClick = { montrerResultat = false; vm.nouvellePartie() }) { Text(s.newGame) } },
            dismissButton = { TextButton(onClick = { montrerResultat = false }) { Text(s.close) } },
        )
    }
}

// ============================================================================================
// Partie en ligne (même écran que la partie solo)
// ============================================================================================

@Composable
fun EcranPartieEnLigne(vm: OnlineViewModel, r: Reglages, s: S, nuit: Boolean, onReglages: () -> Unit, onQuitter: () -> Unit) {
    val e = vm.etat
    var confirmerAbandon by remember { mutableStateOf(false) }
    var montrerResultat by remember { mutableStateOf(false) }
    val fin = vm.dialogueFin
    LaunchedEffect(fin) {
        if (fin != null) { delay(700); montrerResultat = true } else montrerResultat = false
    }
    val adversaire = e.adversaire.ifEmpty { s.opponent }
    val finie = e.phase == PhaseEnLigne.PARTIE_FINIE || e.issue != Issue.AUCUNE
    val monTour = e.phase == PhaseEnLigne.EN_PARTIE && e.partieValide && e.aMonTour
    val traitBlanc = e.fen.contains(" w ")
    BackHandler(enabled = vm.selection != null) { vm.deselectionner() }
    val statut = when {
        finie -> when (e.issue) {
            Issue.VICTOIRE_P1 -> if (e.jeSuisBlanc) s.victory else s.defeat
            Issue.VICTOIRE_P2 -> if (e.jeSuisBlanc) s.defeat else s.victory
            Issue.ABANDONNEE -> s.opponentLeft
            else -> s.draw
        }
        !e.partieValide -> s.connectingGame
        vm.apercu != null -> s.sendingMove
        vm.chercheIndice -> s.searchingHint
        monTour && vm.indice != null -> "${s.hint} : ${vm.indiceNotation}"
        monTour && e.caseEchec >= 0 -> s.checkYourTurn
        monTour -> s.yourTurn + if (e.nulleReclamable) " · ${s.drawClaimable}" else ""
        else -> s.turnOf(adversaire)
    }

    EcranJeu(
        titre = "${s.appTitle} · ${s.onlineTitle}",
        s = s, reglages = r,
        vue = VueDamier(
            plateau = vm.apercu ?: e.plateau, blancEnBas = e.jeSuisBlanc, selection = vm.selection,
            destinations = vm.destinations, dernierCoup = if (vm.apercu != null) null else e.dernierCoup,
            caseEchec = if (vm.apercu != null) -1 else e.caseEchec,
            bleu = vm.coupMontre(), coordonnees = r.coordonnees, theme = ThemesDamier[r.themeDamier], nuit = nuit,
        ),
        onCase = vm::toucherCase,
        statut = statut, alerte = monTour && e.caseEchec >= 0,
        moiBlanc = e.jeSuisBlanc, nomAdversaire = adversaire,
        traitAMoi = !finie && traitBlanc == e.jeSuisBlanc, partieFinie = finie, reflechit = false,
        analyse = vm.analyse.etat, cle = e.fen, monTour = monTour && vm.apercu == null,
        notations = e.notations,
        icones = { IconButton(onClick = onReglages, modifier = Modifier.anneauFocus(CircleShape)) { Icon(Icons.Default.Settings, contentDescription = s.settings) } },
        boutons = {
            if (!finie) {
                BoutonAction(Modifier.weight(1f), s.claimDraw, { Icon(Icons.Default.DragHandle, null) },
                             vm::reclamerNulle, enabled = e.nulleReclamable)
                BoutonAction(Modifier.weight(1f), s.resign, { Icon(Icons.Default.Flag, null) },
                             { confirmerAbandon = true }, enabled = e.partieValide)
                BoutonAction(Modifier.weight(1f), s.hint, { Icon(Icons.Default.Lightbulb, null) },
                             vm::demanderIndice, enabled = monTour && !vm.chercheIndice && vm.apercu == null)
            } else {
                BoutonAction(Modifier.weight(1f), s.backToLobby, { Icon(Icons.Default.Public, null) }, vm::retourAuLobby)
                BoutonAction(Modifier.weight(1f), s.quitOnline, { Icon(Icons.AutoMirrored.Filled.ExitToApp, null) }, onQuitter)
            }
        },
    )

    if (vm.promotion != null) {
        DialoguePromotion(s, e.jeSuisBlanc, onChoix = vm::choisirPromotion, onAnnuler = vm::annulerPromotion)
    }
    if (confirmerAbandon) Confirmation(s.resign, s.confirmResign, s, vm::abandonner) { confirmerAbandon = false }
    if (montrerResultat && fin != null) DialogueFinEnLigne(fin, adversaire, s, vm)
}

/** Boîte de résultat d'une partie en ligne (aussi affichée au salon après un abandon). */
@Composable
fun DialogueFinEnLigne(fin: FinEnLigne, adversaire: String, s: S, vm: OnlineViewModel) {
    val (titre, texte) = when (fin) {
        FinEnLigne.VICTOIRE -> s.victory to s.mateWonVs(adversaire)
        FinEnLigne.DEFAITE -> s.defeat to s.mateLostVs(adversaire)
        FinEnLigne.PAT -> s.draw to s.drawStalemate
        FinEnLigne.NULLE -> s.draw to s.draw
        FinEnLigne.ADVERSAIRE_PARTI -> s.victory to s.opponentLeft
        FinEnLigne.ABANDON -> s.defeat to s.youResigned
    }
    val auSalon = fin == FinEnLigne.ABANDON
    AlertDialog(
        onDismissRequest = { vm.fermerDialogueFin() },
        title = { Text(titre, fontWeight = FontWeight.Bold) },
        text = { Text(texte) },
        confirmButton = {
            TextButton(onClick = { if (auSalon) vm.fermerDialogueFin() else vm.retourAuLobby() }) {
                Text(if (auSalon) s.close else s.backToLobby)
            }
        },
        dismissButton = {
            if (!auSalon) TextButton(onClick = { vm.fermerDialogueFin() }) { Text(s.close) }
        },
    )
}

// ============================================================================================
// Écran de jeu commun : en-tête, cartes des joueurs, échiquier, analyse, coups, boutons
// ============================================================================================

@Composable
private fun EcranJeu(
    titre: String,
    s: S,
    reglages: Reglages,
    vue: VueDamier,
    onCase: (Int) -> Unit,
    statut: String,
    alerte: Boolean,
    moiBlanc: Boolean,
    nomAdversaire: String,
    traitAMoi: Boolean,
    partieFinie: Boolean,
    reflechit: Boolean,
    analyse: EtatAnalyse,
    cle: String,
    monTour: Boolean,
    notations: List<String>,
    icones: @Composable RowScope.() -> Unit,
    boutons: @Composable RowScope.() -> Unit,
) {
    val tv = LocalTv.current
    var montrerHistorique by remember { mutableStateOf(false) }
    if (montrerHistorique) DialogueHistorique(s, notations) { montrerHistorique = false }
    val focusDamier = remember { FocusRequester() }
    // Sur une TV, l'échiquier reprend le focus à chaque nouvelle position : on rejoue aussitôt
    // à la télécommande, sans revenir chercher l'échiquier depuis les boutons.
    LaunchedEffect(vue.plateau, tv) {
        if (tv) runCatching { focusDamier.requestFocus() }
    }
    Scaffold { marges ->
        BoxWithConstraints(
            Modifier
                .fillMaxSize()
                .background(MaterialTheme.colorScheme.background)
                .padding(marges)
                // TV : marge de sécurité, certains téléviseurs rognent les bords de l'image
                .padding(horizontal = if (tv) 40.dp else 12.dp, vertical = if (tv) 24.dp else 12.dp)
        ) {
            // Capturées ici : dans les Row/Column imbriquées, maxHeight n'est plus accessible
            // implicitement (les portées de mise en page sont des DSL marqués).
            val hauteur = maxHeight
            val paysage = maxWidth > hauteur * 1.15f
            val entete: @Composable ColumnScope.() -> Unit = {
                EnTete(titre, statut, alerte, reflechit) {
                    // Historique de la partie : sur demande seulement, l'écran de jeu reste dégagé
                    IconButton(onClick = { montrerHistorique = true }, modifier = Modifier.anneauFocus(CircleShape)) {
                        Icon(Icons.Default.History, contentDescription = s.history)
                    }
                    icones()
                }
                Spacer(Modifier.height(6.dp))
                CartesJoueurs(s, vue.plateau, moiBlanc, nomAdversaire, traitAMoi, partieFinie)
            }
            val damier: @Composable (Modifier) -> Unit = { m ->
                Card(
                    modifier = m,
                    shape = RoundedCornerShape(16.dp),
                    elevation = CardDefaults.cardElevation(4.dp),
                    colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface),
                ) {
                    ChessBoard(vue = vue, onCase = onCase, modifier = Modifier.padding(8.dp), demandeFocus = focusDamier)
                }
            }
            val reste: @Composable ColumnScope.() -> Unit = {
                if (reglages.afficherEval || reglages.afficherMeilleur) {
                    Spacer(Modifier.height(10.dp))
                    CarteAnalyse(s, reglages, analyse, cle, monTour, partieFinie)
                }
                Spacer(Modifier.height(10.dp))
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp), content = boutons)
            }
            if (paysage) {
                Row(Modifier.fillMaxSize(), horizontalArrangement = Arrangement.spacedBy(16.dp)) {
                    damier(Modifier.size(hauteur))
                    Column(Modifier.weight(1f).verticalScroll(rememberScrollState())) {
                        entete()
                        reste()
                    }
                }
            } else {
                Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState())) {
                    entete()
                    Spacer(Modifier.height(8.dp))
                    damier(Modifier.fillMaxWidth())
                    reste()
                }
            }
        }
    }
}

@Composable
private fun EnTete(titre: String, statut: String, alerte: Boolean, reflechit: Boolean, icones: @Composable RowScope.() -> Unit) {
    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(titre, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    statut,
                    color = if (alerte) Color(0xFFEF4444) else MaterialTheme.colorScheme.primary,
                    fontWeight = if (alerte) FontWeight.Bold else FontWeight.Normal,
                    style = MaterialTheme.typography.bodyMedium,
                    maxLines = 2,
                )
                if (reflechit) {
                    Spacer(Modifier.width(8.dp))
                    CircularProgressIndicator(Modifier.size(14.dp), strokeWidth = 2.dp)
                }
            }
        }
        Row(content = icones)
    }
}

/**
 * Historique de la partie, en notation algébrique, sur deux colonnes (Blancs, Noirs). Ouvert à
 * la fin, sur les derniers coups ; le dernier coup joué est mis en évidence.
 */
@Composable
private fun DialogueHistorique(s: S, notations: List<String>, onFermer: () -> Unit) {
    val defilement = rememberScrollState()
    LaunchedEffect(notations.size) { defilement.scrollTo(defilement.maxValue) }
    AlertDialog(
        onDismissRequest = onFermer,
        title = { Text(s.historyTitle) },
        text = {
            if (notations.isEmpty()) {
                Text(s.noMoves, color = MaterialTheme.colorScheme.onSurface.copy(alpha = 0.7f))
            } else {
                Column(Modifier.fillMaxWidth().heightIn(max = 360.dp).verticalScroll(defilement)) {
                    for (i in notations.indices step 2) {
                        Row(Modifier.fillMaxWidth().padding(vertical = 3.dp), verticalAlignment = Alignment.CenterVertically) {
                            Text("${i / 2 + 1}.", modifier = Modifier.width(40.dp),
                                 color = MaterialTheme.colorScheme.onSurface.copy(alpha = 0.6f))
                            for (j in i..i + 1) {
                                val texte = notations.getOrNull(j) ?: ""
                                val dernier = j == notations.lastIndex
                                Text(texte, modifier = Modifier.weight(1f),
                                     fontWeight = if (dernier) FontWeight.Bold else FontWeight.Normal,
                                     color = if (dernier) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurface)
                            }
                        }
                    }
                }
            }
        },
        confirmButton = {
            TextButton(onClick = onFermer, modifier = Modifier.anneauFocus(RoundedCornerShape(20.dp))) { Text(s.close) }
        },
    )
}

/** Les deux camps : couleur, nom, pièces prises et avance matérielle ; le camp au trait en évidence. */
@Composable
private fun CartesJoueurs(s: S, plateau: String, moiBlanc: Boolean, adversaire: String, traitAMoi: Boolean, finie: Boolean) {
    val bilan = remember(plateau) { bilanMateriel(plateau) }
    val moi = if (moiBlanc) bilan.prisesBlancs else bilan.prisesNoirs
    val lui = if (moiBlanc) bilan.prisesNoirs else bilan.prisesBlancs
    val avance = if (moiBlanc) bilan.avanceBlancs else -bilan.avanceBlancs
    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
        CarteJoueur("${s.you} (${if (moiBlanc) s.whites else s.blacks})", moiBlanc, moi,
                    if (avance > 0) "+$avance" else "", !finie && traitAMoi, Modifier.weight(1f))
        CarteJoueur(adversaire, !moiBlanc, lui,
                    if (avance < 0) "+${-avance}" else "", !finie && !traitAMoi, Modifier.weight(1f))
    }
}

@Composable
private fun CarteJoueur(nom: String, blanc: Boolean, prises: String, avance: String, actif: Boolean, modifier: Modifier) {
    val fond = if (actif) MaterialTheme.colorScheme.primary.copy(alpha = 0.15f)
               else MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.5f)
    val texte = if (actif) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurface.copy(alpha = 0.8f)
    Column(modifier.clip(RoundedCornerShape(8.dp)).background(fond).padding(horizontal = 10.dp, vertical = 6.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Box(
                Modifier.size(12.dp).clip(CircleShape)
                    .background(if (blanc) Palette.pieceBlancheFond else Palette.pieceNoireFond)
                    .border(1.dp, Color(0x55808080), CircleShape)
            )
            Spacer(Modifier.width(6.dp))
            Text(nom, color = texte, fontWeight = if (actif) FontWeight.SemiBold else FontWeight.Normal,
                 style = MaterialTheme.typography.bodyMedium, maxLines = 1, overflow = TextOverflow.Ellipsis,
                 modifier = Modifier.weight(1f, fill = false))
            if (avance.isNotEmpty()) {
                Spacer(Modifier.width(6.dp))
                Text(avance, color = texte, fontWeight = FontWeight.Bold, style = MaterialTheme.typography.bodyMedium)
            }
        }
        // Pièces prises à l'adversaire (glyphes pleins, comme sur l'échiquier)
        Text(prises.ifEmpty { " " }, fontSize = 14.sp, letterSpacing = (-1).sp, maxLines = 1,
             overflow = TextOverflow.Ellipsis, color = MaterialTheme.colorScheme.onSurface.copy(alpha = 0.85f))
    }
}

private class Bilan(val prisesBlancs: String, val prisesNoirs: String, val avanceBlancs: Int)

/** Pièces prises par chaque camp (pièces manquantes de l'autre) et avance matérielle, en pions. */
private fun bilanMateriel(plateau: String): Bilan {
    val depart = mapOf('q' to 1, 'r' to 2, 'b' to 2, 'n' to 2, 'p' to 8)
    val valeur = mapOf('q' to 9, 'r' to 5, 'b' to 3, 'n' to 3, 'p' to 1)
    var materiel = 0
    val blancs = HashMap<Char, Int>()
    val noirs = HashMap<Char, Int>()
    for (c in plateau) {
        if (c == '.' || c.lowercaseChar() == 'k') continue
        val t = c.lowercaseChar()
        if (c.isUpperCase()) { blancs[t] = (blancs[t] ?: 0) + 1; materiel += valeur[t] ?: 0 }
        else { noirs[t] = (noirs[t] ?: 0) + 1; materiel -= valeur[t] ?: 0 }
    }
    fun prises(adverses: Map<Char, Int>) = buildString {
        for (t in listOf('q', 'r', 'b', 'n', 'p'))
            repeat(maxOf(0, (depart[t] ?: 0) - (adverses[t] ?: 0))) { append(glyphe(t)) }
    }
    return Bilan(prisesBlancs = prises(noirs), prisesNoirs = prises(blancs), avanceBlancs = materiel)
}

/** Carte d'évaluation, comme sous Windows, Linux et sur le web. */
@Composable
private fun CarteAnalyse(s: S, r: Reglages, a: EtatAnalyse, cle: String, monTour: Boolean, finie: Boolean) {
    // Le temps de l'analyse en cours avance en continu, comme sous Windows
    var maintenant by remember { mutableLongStateOf(SystemClock.elapsedRealtime()) }
    LaunchedEffect(a.enCours, a.debut) {
        while (a.enCours) { maintenant = SystemClock.elapsedRealtime(); delay(500) }
    }
    val courante = a.cle == cle && a.connue
    var verdict = ""
    var part = 0.5f
    if (r.afficherEval) {
        when {
            !monTour -> verdict = if (finie) "—" else s.duringYourTurn
            !courante -> verdict = s.analyzing
            a.matBlancs != 0 -> { verdict = s.mateFor(a.matBlancs > 0, abs(a.matBlancs)); part = if (a.matBlancs > 0) 0.97f else 0.03f }
            abs(a.scoreBlancs) < 10 -> verdict = s.equal
            else -> {
                verdict = s.formatNombre(abs(a.scoreBlancs) / 100.0, 1) + " " + if (a.scoreBlancs > 0) s.favorWhite else s.favorBlack
                part = (0.5 + 0.45 * tanh(a.scoreBlancs / 400.0)).toFloat()
            }
        }
    } else {
        verdict = when {
            !monTour -> if (finie) "" else s.duringYourTurn
            courante -> a.notation
            else -> s.analyzing
        }
    }
    Card(
        shape = RoundedCornerShape(12.dp),
        colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface),
    ) {
        Column(Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 10.dp)) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                Text(if (r.afficherEval) s.evaluation else s.bestMove, fontWeight = FontWeight.Bold,
                     style = MaterialTheme.typography.bodyMedium)
                Text(verdict, style = MaterialTheme.typography.bodyMedium, maxLines = 1, overflow = TextOverflow.Ellipsis,
                     color = if (r.afficherEval) MaterialTheme.colorScheme.onSurface.copy(alpha = 0.7f) else MaterialTheme.colorScheme.primary,
                     fontWeight = if (r.afficherEval) FontWeight.Normal else FontWeight.Bold,
                     modifier = Modifier.padding(start = 10.dp))
            }
            if (r.afficherEval) {
                Spacer(Modifier.height(8.dp))
                Canvas(Modifier.fillMaxWidth().height(8.dp)) {
                    drawRoundRect(Color(0xFF1E293B), cornerRadius = CornerRadius(4.dp.toPx()))
                    drawRoundRect(Color(0xFFE2E8F0), size = Size(size.width * part, size.height), cornerRadius = CornerRadius(4.dp.toPx()))
                }
            }
            if (courante && monTour) {
                val gauche = when {
                    a.legaux == 1 -> s.forcedMove + if (r.afficherMeilleur) " : ${a.notation}" else ""
                    r.afficherMeilleur && r.afficherEval && a.notation.isNotEmpty() ->
                        "${s.depth} ${a.profondeur} · ${s.bestMove.lowercase()} ${a.notation}"
                    else -> "${s.depth} ${a.profondeur}"
                }
                val ms = if (a.enCours) maintenant - a.debut else a.duree
                val droite = (if (a.enCours) "${ms / 1000} s" else s.formatNombre(ms / 1000.0, 1) + " s") +
                             if (a.noeuds > 0) " · " + s.formatNombre(a.noeuds / 1e6, 1) + " " + s.positions else ""
                Spacer(Modifier.height(6.dp))
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                    Text(gauche, style = MaterialTheme.typography.labelSmall, maxLines = 1, overflow = TextOverflow.Ellipsis,
                         color = MaterialTheme.colorScheme.onSurface.copy(alpha = 0.6f), modifier = Modifier.weight(1f, fill = false))
                    Text(droite, style = MaterialTheme.typography.labelSmall, maxLines = 1,
                         color = MaterialTheme.colorScheme.onSurface.copy(alpha = 0.6f), modifier = Modifier.padding(start = 8.dp))
                }
            }
        }
    }
}

/** Bouton de l'écran de jeu, aussi utilisé au salon ([EcranEnLigne]) pour garder le même style. */
@Composable
fun BoutonAction(modifier: Modifier, libelle: String, icone: @Composable () -> Unit, onClick: () -> Unit, enabled: Boolean = true) {
    // Icône au-dessus du libellé : trois boutons côte à côte sur un téléphone de 360 dp
    // laissent trop peu de place au texte à côté de l'icône (« Remis beanspruchen »).
    Button(onClick = onClick, enabled = enabled, modifier = modifier.height(60.dp).anneauFocus(RoundedCornerShape(30.dp)),
           contentPadding = PaddingValues(horizontal = 6.dp, vertical = 4.dp)) {
        Column(horizontalAlignment = Alignment.CenterHorizontally) {
            icone()
            Spacer(Modifier.size(2.dp))
            Text(libelle, maxLines = 1, softWrap = false, overflow = TextOverflow.Ellipsis,
                 style = MaterialTheme.typography.labelMedium)
        }
    }
}

@Composable
private fun Confirmation(titre: String, texte: String, s: S, onOui: () -> Unit, onFermer: () -> Unit) {
    AlertDialog(
        onDismissRequest = onFermer,
        title = { Text(titre) },
        text = { Text(texte) },
        confirmButton = { TextButton(onClick = { onFermer(); onOui() }) { Text(s.confirm) } },
        dismissButton = { TextButton(onClick = onFermer) { Text(s.cancel) } },
    )
}

@Composable
fun DialoguePromotion(s: S, blanc: Boolean, onChoix: (Piece) -> Unit, onAnnuler: () -> Unit) {
    val choix = listOf(Piece.DAME to 'q', Piece.TOUR to 'r', Piece.FOU to 'b', Piece.CAVALIER to 'n')
    AlertDialog(
        onDismissRequest = onAnnuler,
        title = { Text(s.promoteTo) },
        confirmButton = {},
        dismissButton = { TextButton(onClick = onAnnuler) { Text(s.cancel) } },
        text = {
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
                choix.forEach { (piece, lettre) ->
                    OutlinedButton(onClick = { onChoix(piece) }, modifier = Modifier.weight(1f).height(64.dp).anneauFocus(RoundedCornerShape(32.dp)),
                                   contentPadding = PaddingValues(2.dp)) {
                        // La pièce telle qu'elle apparaîtra sur l'échiquier, dans sa couleur
                        Canvas(Modifier.size(48.dp)) {
                            dessinerPiece(if (blanc) lettre.uppercaseChar() else lettre, size.width / 2, size.height / 2, size.width)
                        }
                    }
                }
            }
        },
    )
}

// ============================================================================================
// Paramètres
// ============================================================================================

@OptIn(ExperimentalMaterial3Api::class, ExperimentalLayoutApi::class)
@Composable
fun EcranReglages(r: Reglages, s: S, onRetour: () -> Unit, onModifier: ((Reglages) -> Reglages) -> Unit) {
    Scaffold(
        topBar = {
            TopAppBar(
                title = { Text(s.settings) },
                navigationIcon = {
                    IconButton(onClick = onRetour, modifier = Modifier.anneauFocus(CircleShape)) { Icon(Icons.AutoMirrored.Filled.ArrowBack, contentDescription = null) }
                },
            )
        }
    ) { marges ->
        Column(
            Modifier.padding(marges).verticalScroll(rememberScrollState()).padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(14.dp),
        ) {
            Text(s.appearance, fontWeight = FontWeight.Bold)
            FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                listOf(ModeTheme.SYSTEME to s.system, ModeTheme.CLAIR to s.light, ModeTheme.SOMBRE to s.dark).forEach { (mode, nom) ->
                    FilterChip(selected = r.modeTheme == mode, onClick = { onModifier { it.copy(modeTheme = mode) } }, label = { Text(nom) },
                               modifier = Modifier.anneauFocus(RoundedCornerShape(8.dp)))
                }
            }
            Text(s.boardTheme)
            FlowRow(horizontalArrangement = Arrangement.spacedBy(10.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                ThemesDamier.forEachIndexed { i, th ->
                    val choisi = r.themeDamier == i
                    Column(horizontalAlignment = Alignment.CenterHorizontally,
                           modifier = Modifier.anneauFocus(RoundedCornerShape(8.dp)).clickable { onModifier { it.copy(themeDamier = i) } }.padding(4.dp)) {
                        // Aperçu : un coin d'échiquier
                        Column(
                            Modifier.size(40.dp).clip(RoundedCornerShape(8.dp))
                                .border(if (choisi) 3.dp else 1.dp,
                                        if (choisi) MaterialTheme.colorScheme.primary else Color.Gray,
                                        RoundedCornerShape(8.dp))
                        ) {
                            Row(Modifier.weight(1f)) {
                                Box(Modifier.weight(1f).fillMaxSize().background(th.claireJour))
                                Box(Modifier.weight(1f).fillMaxSize().background(th.sombreJour))
                            }
                            Row(Modifier.weight(1f)) {
                                Box(Modifier.weight(1f).fillMaxSize().background(th.sombreJour))
                                Box(Modifier.weight(1f).fillMaxSize().background(th.claireJour))
                            }
                        }
                        Text(s.themeNames[i], style = MaterialTheme.typography.labelSmall)
                    }
                }
            }

            Text(s.aids, fontWeight = FontWeight.Bold)
            LigneInterrupteur(s.showEval, r.afficherEval) { v -> onModifier { it.copy(afficherEval = v) } }
            LigneInterrupteur(s.showBest, r.afficherMeilleur) { v -> onModifier { it.copy(afficherMeilleur = v) } }
            LigneInterrupteur(s.showCoords, r.coordonnees) { v -> onModifier { it.copy(coordonnees = v) } }
            LigneInterrupteur(s.autoQueen, r.promotionAuto) { v -> onModifier { it.copy(promotionAuto = v) } }
            LigneInterrupteur(s.sounds, r.sons) { v -> onModifier { it.copy(sons = v) } }

            Text(s.aiLevel, fontWeight = FontWeight.Bold)
            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Niveau.entries.forEachIndexed { i, n ->
                    FilterChip(selected = r.niveau == n, onClick = { onModifier { it.copy(niveau = n) } },
                               label = { Text(s.levelNames[i], maxLines = 1) }, modifier = Modifier.anneauFocus(RoundedCornerShape(8.dp)))
                }
            }

            Text(s.language, fontWeight = FontWeight.Bold)
            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                listOf(LangueApp.SYSTEME to s.system, LangueApp.FR to "FR", LangueApp.EN to "EN",
                       LangueApp.ES to "ES", LangueApp.DE to "DE", LangueApp.IT to "IT").forEach { (l, nom) ->
                    FilterChip(selected = r.langue == l, onClick = { onModifier { it.copy(langue = l) } }, label = { Text(nom) },
                               modifier = Modifier.anneauFocus(RoundedCornerShape(8.dp)))
                }
            }
            Text(s.engineNote, style = MaterialTheme.typography.bodySmall,
                 color = MaterialTheme.colorScheme.onSurface.copy(alpha = 0.6f))
        }
    }
}

@Composable
private fun LigneInterrupteur(libelle: String, valeur: Boolean, onChange: (Boolean) -> Unit) {
    Row(
        Modifier.fillMaxWidth().heightIn(min = 44.dp).anneauFocus(RoundedCornerShape(10.dp)).clip(RoundedCornerShape(10.dp))
            .background(MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.5f))
            .clickable { onChange(!valeur) }.padding(horizontal = 12.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(libelle, modifier = Modifier.weight(1f))
        // Toute la ligne bascule l'option : l'interrupteur n'est qu'un indicateur (un seul
        // arrêt de focus par ligne à la télécommande).
        Switch(checked = valeur, onCheckedChange = null)
    }
}
