// SPDX-License-Identifier: GPL-3.0-or-later
package org.quidam.echecs

import java.util.Locale

/** Langue de l'interface : Système suit l'appareil. */
enum class LangueApp(val code: String) { SYSTEME(""), FR("fr"), EN("en"), ES("es"), DE("de"), IT("it") }

/** Langue effective (jamais SYSTEME). */
fun langueEffective(l: LangueApp): LangueApp {
    if (l != LangueApp.SYSTEME) return l
    return when (Locale.getDefault().language) {
        "fr" -> LangueApp.FR
        "es" -> LangueApp.ES
        "de" -> LangueApp.DE
        "it" -> LangueApp.IT
        else -> LangueApp.EN
    }
}

/** Langue du moteur (lettres de la notation), dans l'ordre de `core/game/langue.h`. */
fun LangueApp.versMoteur(): Langue = when (langueEffective(this)) {
    LangueApp.FR -> Langue.FR
    LangueApp.DE -> Langue.DE
    LangueApp.IT -> Langue.IT
    LangueApp.ES -> Langue.ES
    else -> Langue.EN
}

/**
 * Textes de l'interface, en cinq langues (mêmes libellés que les versions Windows, Linux et
 * web). Une ligne par texte : français, anglais, espagnol, allemand, italien.
 */
class S(langue: LangueApp) {
    private val i = when (langueEffective(langue)) {
        LangueApp.FR -> 0; LangueApp.EN -> 1; LangueApp.ES -> 2; LangueApp.DE -> 3; else -> 4
    }
    private fun t(vararg v: String) = v[i]
    val code = langueEffective(langue).code

    val appTitle = t("Échecs", "Chess", "Ajedrez", "Schach", "Scacchi")
    val levelNames = listOf(
        t("Débutant", "Beginner", "Principiante", "Anfänger", "Principiante"),
        t("Facile", "Easy", "Fácil", "Leicht", "Facile"),
        t("Moyen", "Medium", "Medio", "Mittel", "Medio"),
        t("Avancé", "Advanced", "Avanzado", "Fortgeschritten", "Avanzato"),
    )
    val onlineTitle = t("En ligne", "Online", "En línea", "Online", "Online")
    val you = t("Vous", "You", "Tú", "Sie", "Tu")
    val ai = t("Ordinateur", "Computer", "Ordenador", "Computer", "Computer")
    val opponent = t("Adversaire", "Opponent", "Rival", "Gegner", "Avversario")
    val whites = t("Blancs", "White", "Blancas", "Weiß", "Bianco")
    val blacks = t("Noirs", "Black", "Negras", "Schwarz", "Nero")
    val yourTurn = t("À vous de jouer", "Your move", "Te toca", "Sie sind am Zug", "Tocca a te")
    val checkYourTurn = t("Échec ! À vous de jouer", "Check! Your move", "¡Jaque! Te toca", "Schach! Sie sind am Zug", "Scacco! Tocca a te")
    val aiThinking = t("L’ordinateur réfléchit…", "The computer is thinking…", "El ordenador está pensando…", "Der Computer denkt nach…", "Il computer sta pensando…")
    fun turnOf(n: String) = t("Au tour de $n…", "$n to move…", "Le toca a $n…", "$n ist am Zug…", "Tocca a $n…")
    val sendingMove = t("Envoi du coup…", "Sending move…", "Enviando la jugada…", "Zug wird gesendet…", "Invio della mossa…")
    val connectingGame = t("Chargement de la partie…", "Loading the game…", "Cargando la partida…", "Partie wird geladen…", "Caricamento della partita…")
    val searchingHint = t("Recherche d’un indice…", "Looking for a hint…", "Buscando una pista…", "Tipp wird gesucht…", "Ricerca di un suggerimento…")

    val newGame = t("Nouvelle partie", "New game", "Nueva partida", "Neue Partie", "Nuova partita")
    val undo = t("Annuler", "Undo", "Deshacer", "Zurück", "Annulla")
    val hint = t("Indice", "Hint", "Pista", "Tipp", "Suggerimento")
    val flip = t("Changer de couleur", "Switch colour", "Cambiar de color", "Farbe wechseln", "Cambia colore")
    val online = t("Jouer en ligne", "Play online", "Jugar en línea", "Online spielen", "Gioca online")
    val history = t("Historique", "History", "Historial", "Verlauf", "Cronologia")
    val historyTitle = t("Historique de la partie", "Game history", "Historial de la partida", "Partieverlauf", "Cronologia della partita")
    val noMoves = t("Aucun coup joué pour l’instant.", "No moves played yet.", "Todavía no se ha jugado ninguna jugada.", "Noch kein Zug gespielt.", "Nessuna mossa giocata finora.")
    val settings = t("Paramètres", "Settings", "Ajustes", "Einstellungen", "Impostazioni")
    val claimDraw = t("Réclamer la nulle", "Claim draw", "Reclamar tablas", "Remis beanspruchen", "Richiedi patta")
    val resign = t("Abandonner", "Resign", "Abandonar", "Aufgeben", "Abbandona")
    val backToLobby = t("Retour au salon", "Back to lobby", "Volver a la sala", "Zurück zur Lobby", "Torna alla sala")
    val quitOnline = t("Quitter", "Leave", "Salir", "Verlassen", "Esci")
    val close = t("Fermer", "Close", "Cerrar", "Schließen", "Chiudi")
    val cancel = t("Annuler", "Cancel", "Cancelar", "Abbrechen", "Annulla")
    val confirm = t("Confirmer", "Confirm", "Confirmar", "Bestätigen", "Conferma")
    val confirmNewGame = t("Commencer une nouvelle partie ? La partie en cours sera perdue.", "Start a new game? The current game will be lost.", "¿Empezar una nueva partida? Se perderá la partida en curso.", "Neue Partie beginnen? Die laufende Partie geht verloren.", "Iniziare una nuova partita? La partita in corso andrà persa.")
    val confirmFlip = t("Recommencer une partie avec l’autre couleur ? La partie en cours sera perdue.", "Start again with the other colour? The current game will be lost.", "¿Empezar de nuevo con el otro color? Se perderá la partida en curso.", "Mit der anderen Farbe neu beginnen? Die laufende Partie geht verloren.", "Ricominciare con l’altro colore? La partita in corso andrà persa.")
    val confirmResign = t("Abandonner la partie ? Elle sera comptée perdue.", "Resign the game? It will count as a loss.", "¿Abandonar la partida? Contará como derrota.", "Partie aufgeben? Sie wird als verloren gewertet.", "Abbandonare la partita? Sarà contata come persa.")
    val promoteTo = t("Promouvoir le pion en", "Promote the pawn to", "Promocionar el peón a", "Bauer umwandeln in", "Promuovi il pedone a")

    val victory = t("Victoire !", "Victory!", "¡Victoria!", "Sieg!", "Vittoria!")
    val defeat = t("Défaite", "Defeat", "Derrota", "Niederlage", "Sconfitta")
    val draw = t("Partie nulle", "Draw", "Tablas", "Remis", "Patta")
    val mateWon = t("Échec et mat ! Vous avez gagné la partie.", "Checkmate! You won the game.", "¡Jaque mate! Has ganado la partida.", "Schachmatt! Sie haben die Partie gewonnen.", "Scacco matto! Hai vinto la partita.")
    val mateLostAi = t("Échec et mat : l’ordinateur a gagné.", "Checkmate: the computer won.", "Jaque mate: ha ganado el ordenador.", "Schachmatt: Der Computer hat gewonnen.", "Scacco matto: ha vinto il computer.")
    fun mateWonVs(n: String) = t("Échec et mat ! Vous avez battu $n.", "Checkmate! You beat $n.", "¡Jaque mate! Has vencido a $n.", "Schachmatt! Sie haben $n besiegt.", "Scacco matto! Hai battuto $n.")
    fun mateLostVs(n: String) = t("Échec et mat : $n a gagné.", "Checkmate: $n won.", "Jaque mate: ha ganado $n.", "Schachmatt: $n hat gewonnen.", "Scacco matto: ha vinto $n.")
    val drawStalemate = t("Pat : le camp au trait n’a aucun coup légal et son roi n’est pas en échec.", "Stalemate: the side to move has no legal move and is not in check.", "Ahogado: el bando que mueve no tiene jugadas legales y no está en jaque.", "Patt: Die Seite am Zug hat keinen legalen Zug und steht nicht im Schach.", "Stallo: chi deve muovere non ha mosse legali e non è sotto scacco.")
    val drawRepetition = t("Nulle par triple répétition de la position.", "Draw by threefold repetition.", "Tablas por triple repetición.", "Remis durch dreifache Wiederholung.", "Patta per triplice ripetizione.")
    val draw50 = t("Nulle : 50 coups de chaque côté sans prise ni mouvement de pion.", "Draw: 50 moves by each side without a capture or pawn move.", "Tablas: 50 jugadas por bando sin captura ni movimiento de peón.", "Remis: 50 Züge je Seite ohne Schlagen oder Bauernzug.", "Patta: 50 mosse per parte senza catture né mosse di pedone.")
    val drawMaterial = t("Matériel insuffisant : aucun camp ne peut plus mater.", "Insufficient material: neither side can checkmate.", "Material insuficiente: ningún bando puede dar mate.", "Ungenügendes Material: keine Seite kann mehr mattsetzen.", "Materiale insufficiente: nessuno dei due può dare matto.")
    val opponentLeft = t("L’adversaire a quitté la partie.", "Your opponent left the game.", "El rival ha abandonado la partida.", "Der Gegner hat die Partie verlassen.", "L’avversario ha lasciato la partita.")
    val youResigned = t("Vous avez abandonné la partie.", "You resigned the game.", "Has abandonado la partida.", "Sie haben die Partie aufgegeben.", "Hai abbandonato la partita.")
    val drawClaimable = t("Nulle réclamable", "Draw can be claimed", "Se pueden reclamar tablas", "Remis beanspruchbar", "Patta richiedibile")

    // Analyse
    val evaluation = t("Évaluation", "Evaluation", "Evaluación", "Bewertung", "Valutazione")
    val bestMove = t("Meilleur coup", "Best move", "Mejor jugada", "Bester Zug", "Mossa migliore")
    val equal = t("Égalité", "Equal", "Igualdad", "Ausgeglichen", "Parità")
    val favorWhite = t("en faveur des Blancs", "in White’s favour", "a favor de las blancas", "für Weiß", "a favore del Bianco")
    val favorBlack = t("en faveur des Noirs", "in Black’s favour", "a favor de las negras", "für Schwarz", "a favore del Nero")
    fun mateFor(blancs: Boolean, n: Int) = if (blancs)
        t("Les Blancs matent en $n", "White mates in $n", "Las blancas dan mate en $n", "Weiß setzt matt in $n", "Il Bianco dà matto in $n")
    else
        t("Les Noirs matent en $n", "Black mates in $n", "Las negras dan mate en $n", "Schwarz setzt matt in $n", "Il Nero dà matto in $n")
    val depth = t("Prof.", "Depth", "Prof.", "Tiefe", "Prof.")
    val positions = t("M pos.", "M pos.", "M pos.", "Mio. Stell.", "M pos.")
    val forcedMove = t("Coup forcé", "Forced move", "Jugada forzada", "Erzwungener Zug", "Mossa forzata")
    val analyzing = t("Analyse en cours…", "Analysing…", "Analizando…", "Analyse läuft…", "Analisi in corso…")
    val duringYourTurn = t("Pendant votre tour", "During your turn", "Durante tu turno", "Während Ihres Zuges", "Durante il tuo turno")

    // Paramètres
    val appearance = t("Apparence", "Appearance", "Apariencia", "Darstellung", "Aspetto")
    val system = t("Système", "System", "Sistema", "System", "Sistema")
    val light = t("Clair", "Light", "Claro", "Hell", "Chiaro")
    val dark = t("Sombre", "Dark", "Oscuro", "Dunkel", "Scuro")
    val boardTheme = t("Couleur de l’échiquier", "Board colour", "Color del tablero", "Brettfarbe", "Colore della scacchiera")
    val themeNames = listOf(
        t("Vert", "Green", "Verde", "Grün", "Verde"),
        t("Bois", "Wood", "Madera", "Holz", "Legno"),
        t("Bleu", "Blue", "Azul", "Blau", "Blu"),
        t("Gris", "Grey", "Gris", "Grau", "Grigio"),
        t("Brun", "Brown", "Marrón", "Braun", "Marrone"),
    )
    val aids = t("Analyse et aides", "Analysis and aids", "Análisis y ayudas", "Analyse und Hilfen", "Analisi e aiuti")
    val showEval = t("Afficher l’évaluation (score)", "Show evaluation (score)", "Mostrar la evaluación", "Bewertung anzeigen", "Mostra la valutazione")
    val showBest = t("Afficher le meilleur coup", "Show best move", "Mostrar la mejor jugada", "Besten Zug anzeigen", "Mostra la mossa migliore")
    val showCoords = t("Afficher les coordonnées", "Show coordinates", "Mostrar coordenadas", "Koordinaten anzeigen", "Mostra le coordinate")
    val autoQueen = t("Promotion automatique en dame", "Auto-promote to queen", "Promoción automática a dama", "Automatische Umwandlung in Dame", "Promozione automatica a donna")
    val sounds = t("Sons", "Sounds", "Sonidos", "Töne", "Suoni")
    val aiLevel = t("Niveau de l’ordinateur", "Computer level", "Nivel del ordenador", "Computerstärke", "Livello del computer")
    val language = t("Langue", "Language", "Idioma", "Sprache", "Lingua")
    val engineNote = t("Moteur : le même que les versions Windows, Linux et web.", "Engine: the same as the Windows, Linux and web versions.", "Motor: el mismo que las versiones de Windows, Linux y web.", "Engine: dieselbe wie in den Windows-, Linux- und Web-Versionen.", "Motore: lo stesso delle versioni Windows, Linux e web.")

    // Jeu en ligne : connexion et salon
    val yourNickname = t("Votre pseudo", "Your nickname", "Tu apodo", "Ihr Spitzname", "Il tuo nickname")
    val serverAddress = t("Adresse du serveur", "Server address", "Dirección del servidor", "Serveradresse", "Indirizzo del server")
    val serverDefaultNote = t("Laissez l’adresse par défaut pour jouer avec tout le monde.", "Keep the default address to play with everyone.", "Deja la dirección por defecto para jugar con todos.", "Behalten Sie die Standardadresse, um mit allen zu spielen.", "Lascia l’indirizzo predefinito per giocare con tutti.")
    val connect = t("Se connecter", "Connect", "Conectar", "Verbinden", "Connetti")
    val backToSolo = t("Retour au jeu contre l’ordinateur", "Back to playing the computer", "Volver a jugar contra el ordenador", "Zurück zum Spiel gegen den Computer", "Torna a giocare contro il computer")
    val connectedAs = t("Connecté sous", "Connected as", "Conectado como", "Angemeldet als", "Connesso come")
    val playersOnline = t("Joueurs en ligne", "Players online", "Jugadores en línea", "Spieler online", "Giocatori online")
    val noPlayers = t("Aucun autre joueur en ligne pour l’instant.", "No other players online right now.", "No hay otros jugadores en línea ahora mismo.", "Gerade sind keine anderen Spieler online.", "Nessun altro giocatore online al momento.")
    val challenge = t("Défier", "Challenge", "Desafiar", "Herausfordern", "Sfida")
    fun challengesYou(n: String) = t("$n vous défie !", "$n challenges you!", "¡$n te desafía!", "$n fordert Sie heraus!", "$n ti sfida!")
    val soloMeanwhile = t("Jouer en solo en attendant", "Play solo meanwhile", "Jugar solo mientras tanto", "Inzwischen solo spielen", "Gioca da solo nel frattempo")
    // Libellés courts des boutons du salon (deux par ligne, icône au-dessus)
    val soloMeanwhileShort = t("Solo en attendant", "Solo meanwhile", "Solo mientras", "Solo inzwischen", "Solo nel frattempo")
    val backShort = t("Retour", "Back", "Volver", "Zurück", "Indietro")
    val leaveLobby = t("Quitter le salon", "Leave the lobby", "Salir de la sala", "Lobby verlassen", "Esci dalla sala")
    val challengeReceived = t("Défi reçu", "Challenge received", "Desafío recibido", "Herausforderung erhalten", "Sfida ricevuta")
    fun challengeInvite(n: String) = t("$n vous propose une partie en ligne. Votre partie contre l’ordinateur sera mise de côté.", "$n invites you to an online game. Your game against the computer will be set aside.", "$n le propone una partida en línea. Su partida contra el ordenador quedará en espera.", "$n lädt Sie zu einer Online-Partie ein. Ihre Partie gegen den Computer wird beiseitegelegt.", "$n ti propone una partita in linea. La partita contro il computer sarà messa da parte.")
    val inLobbyHint = t("Inscrit au salon : un défi reçu s’affichera ici", "In the lobby: an incoming challenge will show up here", "En la sala: un desafío recibido aparecerá aquí", "In der Lobby: eine Herausforderung wird hier angezeigt", "In sala: una sfida ricevuta apparirà qui")
    val accept = t("Accepter", "Accept", "Aceptar", "Annehmen", "Accetta")
    val decline = t("Refuser", "Decline", "Rechazar", "Ablehnen", "Rifiuta")
    val waitingReply = t("En attente de réponse…", "Waiting for a reply…", "Esperando respuesta…", "Warte auf Antwort…", "In attesa di risposta…")
    val cancelChallenge = t("Annuler le défi", "Cancel challenge", "Cancelar el desafío", "Herausforderung abbrechen", "Annulla la sfida")

    fun formatNombre(x: Double, decimales: Int): String =
        String.format(Locale.forLanguageTag(code.ifEmpty { "en" }), "%.${decimales}f", x)
}
