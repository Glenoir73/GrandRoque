// SPDX-License-Identifier: GPL-3.0-or-later
// Lang.cpp — Tables de traduction FR → EN / ES / DE / IT de l'interface de bureau (Windows, Linux)
//
// Les textes du cœur commun utilisés par Android et le bot restent dans core/game/langue.cpp ;
// celui-ci ne sert qu'aux clés « tr(L"…") » de desktop/ui/AppCore.cpp.
#include "Lang.h"

#include <cstring>
#include <cwchar>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace ui {
namespace {

Language g_pref     = Language::System;
Language g_current  = Language::French;
std::once_flag     g_initFlag;

// ---------------------------------------------------------------------------
// Table de traduction : clé = français, valeurs = en, es, de, it
// Ordre : English, Spanish, German, Italian
struct Entry {
    const wchar_t* en;
    const wchar_t* es;
    const wchar_t* de;
    const wchar_t* it;
};

// Hash simple pour wchar_t* (pointeurs stables car littéraux)
struct WHash {
    size_t operator()(const wchar_t* s) const {
        size_t h = 14695981039346656037ull;
        for (; *s; ++s) h = (h ^ size_t(*s)) * 1099511628211ull;
        return h;
    }
};
struct WEq {
    bool operator()(const wchar_t* a, const wchar_t* b) const {
        return std::wcscmp(a, b) == 0;
    }
};

using Dict = std::unordered_map<const wchar_t*, Entry, WHash, WEq>;

const Dict& dictionary() {
    static const struct Row {
        const wchar_t* key;
        const wchar_t* en;
        const wchar_t* es;
        const wchar_t* de;
        const wchar_t* it;
    } rows[] = {
        { L"Partie", L"Game", L"Partida", L"Partie", L"Partita" },
        { L"Édition", L"Edit", L"Edición", L"Bearbeiten", L"Modifica" },
        { L"Affichage", L"View", L"Ver", L"Ansicht", L"Visualizza" },
        { L"Aide", L"Help", L"Ayuda", L"Hilfe", L"Aiuto" },
        { L"Nouvelle partie", L"New game", L"Nueva partida", L"Neue Partie", L"Nuova partita" },
        { L"Abandonner", L"Resign", L"Abandonar", L"Aufgeben", L"Abbandonare" },
        { L"Annuler", L"Undo", L"Deshacer", L"Rückgängig", L"Annulla" },
        { L"Rétablir", L"Redo", L"Rehacer", L"Wiederholen", L"Ripristina" },
        { L"Indice", L"Hint", L"Pista", L"Hinweis", L"Suggerimento" },
        { L"Niveau de l'IA", L"AI level", L"Nivel de la IA", L"KI-Stufe", L"Livello IA" },
        { L"Débutant", L"Beginner", L"Principiante", L"Anfänger", L"Principiante" },
        { L"Facile", L"Easy", L"Fácil", L"Leicht", L"Facile" },
        { L"Moyen", L"Medium", L"Medio", L"Mittel", L"Medio" },
        { L"Avancé", L"Advanced", L"Avanzado", L"Fortgeschritten", L"Avanzato" },
        { L"Vert", L"Green", L"Verde", L"Grün", L"Verde" },
        { L"Bleu", L"Blue", L"Azul", L"Blau", L"Blu" },
        { L"Système", L"System", L"Sistema", L"System", L"Sistema" },
        { L"Clair", L"Light", L"Claro", L"Hell", L"Chiaro" },
        { L"Sombre", L"Dark", L"Oscuro", L"Dunkel", L"Scuro" },
        { L"Blancs", L"White", L"Blancas", L"Weiß", L"Bianchi" },
        { L"Noirs", L"Black", L"Negras", L"Schwarz", L"Neri" },
        { L"Adversaire", L"Opponent", L"Adversario", L"Gegner", L"Avversario" },
        { L"&Nouvelle partie\tCtrl+N", L"&New game\tCtrl+N", L"&Nueva partida\tCtrl+N", L"&Neue Partie\tCtrl+N", L"&Nuova partita\tCtrl+N" },
        { L"&Rétablir\tCtrl+Y", L"&Redo\tCtrl+Y", L"&Rehacer\tCtrl+Y", L"&Wiederholen\tCtrl+Y", L"&Ripristina\tCtrl+Y" },
        { L"&Indice\tCtrl+I", L"&Hint\tCtrl+I", L"&Pista\tCtrl+I", L"&Hinweis\tStrg+I", L"&Suggerimento\tCtrl+I" },
        { L"Jouer en &ligne…\tCtrl+L", L"Play &online…\tCtrl+L", L"Jugar en &línea…\tCtrl+L", L"&Online spielen…\tStrg+L", L"Gioca in &linea…\tCtrl+L" },
        { L"&Abandonner la partie", L"&Resign", L"&Abandonar la partida", L"Partie &aufgeben", L"&Abbandona la partita" },
        { L"Copier la &position (FEN)", L"Copy &position (FEN)", L"Copiar la &posición (FEN)", L"&Stellung kopieren (FEN)", L"Copia &posizione (FEN)" },
        { L"C&oller une position (FEN)\tCtrl+V", L"&Paste position (FEN)\tCtrl+V", L"&Pegar una posición (FEN)\tCtrl+V", L"Stellung &einfügen (FEN)\tStrg+V", L"In&colla posizione (FEN)\tCtrl+V" },
        { L"Para&mètres…\tCtrl+,", L"&Settings…\tCtrl+,", L"&Ajustes…\tCtrl+,", L"&Einstellungen…\tStrg+,", L"&Impostazioni…\tCtrl+," },
        { L"&Quitter\tAlt+F4", L"E&xit\tAlt+F4", L"&Salir\tAlt+F4", L"&Beenden\tAlt+F4", L"&Esci\tAlt+F4" },
        { L"&Niveau de l'IA", L"AI &level", L"&Nivel de la IA", L"KI-&Stufe", L"&Livello IA" },
        { L"&Thème", L"&Theme", L"&Tema", L"&Design", L"&Tema" },
        { L"Afficher l'é&valuation (score)", L"Show e&valuation (score)", L"Mostrar la e&valuación (puntuación)", L"&Bewertung anzeigen (Punktzahl)", L"Mostra &valutazione (punteggio)" },
        { L"Afficher le &meilleur coup", L"Show &best move", L"Mostrar la &mejor jugada", L"&Besten Zug anzeigen", L"Mostra la &mossa migliore" },
        { L"&Animer les coups", L"&Animate moves", L"&Animar las jugadas", L"Züge &animieren", L"&Anima le mosse" },
        { L"&Sons", L"&Sounds", L"&Sonidos", L"&Töne", L"&Suoni" },
        { L"Mode m&ini (échiquier seul)\tCtrl+M", L"M&ini mode (board only)\tCtrl+M", L"Modo m&ini (solo el tablero)\tCtrl+M",
          L"M&ini-Modus (nur das Brett)\tCtrl+M", L"Modalità m&ini (solo la scacchiera)\tCtrl+M" },
        { L"&Règles du jeu\tF1", L"Game &rules\tF1", L"&Reglas del juego\tF1", L"Spiel&regeln\tF1", L"&Regole del gioco\tF1" },
        { L"Paramètres", L"Settings", L"Ajustes", L"Einstellungen", L"Impostazioni" },
        { L"Thème de l'application", L"Application theme", L"Tema de la aplicación", L"Anwendungsdesign", L"Tema dell'applicazione" },
        { L"Afficher l'évaluation (score)", L"Show evaluation (score)", L"Mostrar la evaluación (puntuación)", L"Bewertung anzeigen (Punktzahl)", L"Mostra valutazione (punteggio)" },
        { L"Afficher le meilleur coup", L"Show best move", L"Mostrar la mejor jugada", L"Besten Zug anzeigen", L"Mostra la mossa migliore" },
        { L"Animer les coups", L"Animate moves", L"Animar las jugadas", L"Züge animieren", L"Anima le mosse" },
        { L"Sons", L"Sounds", L"Sonidos", L"Töne", L"Suoni" },
        { L"Activé", L"On", L"Activado", L"Ein", L"Attivo" },
        { L"Désactivé", L"Off", L"Desactivado", L"Aus", L"Disattivo" },
        { L"Enregistrer", L"Save", L"Guardar", L"Speichern", L"Salva" },
        { L"Vous", L"You", L"Usted", L"Sie", L"Lei" },
        { L" · niveau ", L" · level ", L" · nivel ", L" · Stufe ", L" · livello " },
        { L"Évaluation", L"Evaluation", L"Evaluación", L"Bewertung", L"Valutazione" },
        { L"Nouvelle partie ?", L"New game?", L"¿Nueva partida?", L"Neue Partie?", L"Nuova partita?" },
        { L"Vous jouez les Noirs", L"You play Black", L"Usted juega con las negras", L"Sie spielen Schwarz", L"Gioca con i neri" },
        { L"\nPartie jouée en ", L"\nGame played in ", L"\nPartida jugada en ", L"\nPartie gespielt in ", L"\nPartita giocata in " },
        { L"Système : langue de l'ordinateur (sinon anglais)", L"System: computer language (else English)", L"Sistema: idioma del equipo (si no, inglés)", L"System: Sprache des Computers (sonst Englisch)", L"Sistema: lingua del computer (o inglese)" },
        { L"Annuler#dialogue", L"Cancel", L"Cancelar", L"Abbrechen", L"Annulla" },
        { L"accès refusé", L"access denied", L"acceso denegado", L"Zugriff verweigert", L"accesso negato" },
        { L"coup illégal", L"illegal move", L"jugada ilegal", L"regelwidriger Zug", L"mossa illegale" },
        { L"introuvable", L"not found", L"no encontrado", L"nicht gefunden", L"non trovato" },
        { L"session inconnue", L"unknown session", L"sesión desconocida", L"unbekannte Sitzung", L"sessione sconosciuta" },
        { L"ce n'est pas votre tour", L"it is not your turn", L"no es tu turno", L"Sie sind nicht am Zug", L"non è il tuo turno" },
        { L"joueur indisponible", L"player unavailable", L"jugador no disponible", L"Spieler nicht verfügbar", L"giocatore non disponibile" },
        { L"requête invalide", L"invalid request", L"solicitud no válida", L"ungültige Anfrage", L"richiesta non valida" },
        { L"L'adversaire", L"The opponent", L"El adversario", L"Der Gegner", L"L'avversario" },
        { L"Victoire ! \U0001F389", L"Victory! \U0001F389", L"¡Victoria! \U0001F389", L"Sieg! \U0001F389", L"Vittoria! \U0001F389" },
        { L"\nServeur : ", L"\nServer: ", L"\nServidor: ", L"\nServer: ", L"\nServer: " },
        { L"Enregistrer", L"Save", L"Guardar", L"Speichern", L"Salva" },
        { L"Fermer", L"Close", L"Cerrar", L"Schließen", L"Chiudi" },
        { L"Continuer", L"Continue", L"Continuar", L"Weiter", L"Continua" },
        { L"Langue de l'interface", L"Interface language", L"Idioma de la interfaz", L"Oberflächensprache", L"Lingua dell'interfaccia" },
        { L"À vous de jouer", L"Your turn", L"Le toca a usted", L"Sie sind am Zug", L"Tocca a lei" },
        { L"Cette pièce ne peut pas bouger", L"This piece cannot move", L"Esta pieza no puede moverse", L"Diese Figur kann nicht ziehen", L"Questo pezzo non può muoversi" },
        { L"En attente du coup de ", L"Waiting for move from ", L"Esperando el movimiento de ", L"Warte auf Zug von ", L"In attesa della mossa di " },
        { L"Recherche d'un indice…", L"Looking for a hint…", L"Buscando una pista…", L"Suche nach einem Hinweis…", L"Ricerca di un suggerimento…" },
        { L"Le moteur analyse la position…", L"Engine is analysing the position…", L"El motor está analizando la posición…", L"Die Engine analysiert die Stellung…", L"Il motore sta analizzando la posizione…" },
        { L"Recherche…", L"Searching…", L"Buscando…", L"Suche…", L"Ricerca…" },
        { L"Analyse", L"Analysis", L"Análisis", L"Analyse", L"Analisi" },
        { L"Analyse en cours…", L"Analysis in progress…", L"Análisis en curso…", L"Analyse läuft…", L"Analisi in corso…" },
        { L"Meilleur coup", L"Best move", L"Mejor jugada", L"Bester Zug", L"Mossa migliore" },
        { L"Activez l'évaluation ou le meilleur coup dans les paramètres.", L"Enable evaluation or best move in the settings.", L"Active la evaluación o la mejor jugada en los ajustes.", L"Aktivieren Sie Bewertung oder besten Zug in den Einstellungen.", L"Attivi la valutazione o la mossa migliore nelle impostazioni." },
        { L"Aucun coup joué", L"No moves played", L"Ninguna jugada", L"Keine Züge gespielt", L"Nessuna mossa giocata" },
        { L"Coups", L"Moves", L"Jugadas", L"Züge", L"Mosse" },
        { L"N°", L"No.", L"N.º", L"Nr.", L"N." },
        { L"Au trait", L"To move", L"Al turno", L"Am Zug", L"Al tratto" },
        { L"Réfléchit…", L"Thinking…", L"Pensando…", L"Denkt nach…", L"Sta pensando…" },
        { L"Votre dernier coup : ", L"Your last move: ", L"Su última jugada: ", L"Ihr letzter Zug: ", L"La sua ultima mossa: " },
        { L"Partie nulle", L"Draw", L"Tablas", L"Remis", L"Patta" },
        { L"Partie nulle.", L"The game is a draw.", L"La partida es tablas.", L"Die Partie endet remis.", L"La partita è patta." },
        { L"Défaite", L"Defeat", L"Derrota", L"Niederlage", L"Sconfitta" },
        { L"La même position est apparue trois fois.", L"The same position occurred three times.", L"La misma posición ha aparecido tres veces.", L"Dieselbe Stellung ist dreimal aufgetreten.", L"La stessa posizione è apparsa tre volte." },
        { L" en faveur des Blancs", L" in favour of White", L" a favor de las blancas", L" zugunsten von Weiß", L" a favore dei bianchi" },
        { L" en faveur des Noirs", L" in favour of Black", L" a favor de las negras", L" zugunsten von Schwarz", L" a favore dei neri" },
        { L"Abandonner la partie ?", L"Resign the game?", L"¿Abandonar la partida?", L"Partie aufgeben?", L"Abbandonare la partita?" },
        { L"La partie en cours sera perdue.", L"The current game will be lost.", L"Se perderá la partida en curso.", L"Die laufende Partie geht verloren.", L"La partita in corso sarà persa." },
        { L"Vous allez reprendre les Blancs. La partie en cours sera abandonnée et une nouvelle partie commencera.", L"You will take White again. The current game will be abandoned and a new game will start.", L"Va a retomar las blancas. Se abandonará la partida en curso y comenzará una nueva.", L"Sie übernehmen wieder Weiß. Die laufende Partie wird abgebrochen und eine neue beginnt.", L"Riprenderà i bianchi. La partita in corso sarà abbandonata e ne inizierà una nuova." },
        { L"Vous jouez les Blancs", L"You play White", L"Usted juega con las blancas", L"Sie spielen Weiß", L"Gioca con i bianchi" },
        { L"Position collée : nouvelle partie", L"Position pasted: new game", L"Posición pegada: nueva partida", L"Stellung eingefügt: neue Partie", L"Posizione incollata: nuova partita" },
        { L"Jouer en ligne", L"Play online", L"Jugar en línea", L"Online spielen", L"Gioca in linea" },
        { L"Pseudo", L"Nickname", L"Apodo", L"Spitzname", L"Nickname" },
        { L"Serveur", L"Server", L"Servidor", L"Server", L"Server" },
        { L"Choisissez un pseudo…", L"Choose a nickname…", L"Elija un apodo…", L"Wählen Sie einen Spitznamen…", L"Scelga un nickname…" },
        { L"Choisissez un pseudo.", L"Choose a nickname.", L"Elija un apodo.", L"Wählen Sie einen Spitznamen.", L"Scelga un nickname." },
        { L"Connexion", L"Connect", L"Conectar", L"Verbinden", L"Connetti" },
        { L"Modifier", L"Edit", L"Modificar", L"Bearbeiten", L"Modifica" },
        { L"Défier", L"Challenge", L"Desafiar", L"Herausfordern", L"Sfida" },
        { L"Accepter", L"Accept", L"Aceptar", L"Annehmen", L"Accetta" },
        { L"Refuser", L"Decline", L"Rechazar", L"Ablehnen", L"Rifiuta" },
        { L"Annuler le défi", L"Cancel challenge", L"Cancelar el desafío", L"Herausforderung abbrechen", L"Annulla sfida" },
        { L"Réessayer", L"Retry", L"Reintentar", L"Erneut versuchen", L"Riprova" },
        { L"Joueurs en ligne", L"Players online", L"Jugadores en línea", L"Spieler online", L"Giocatori online" },
        { L"Connecté. Défiez un joueur ou attendez un défi.", L"Connected. Challenge a player or wait for a challenge.", L"Conectado. Desafíe a un jugador o espere un desafío.", L"Verbunden. Fordern Sie einen Spieler heraus oder warten Sie auf eine Herausforderung.", L"Connesso. Sfidi un giocatore o aspetti una sfida." },
        { L"Pseudo visible des autres joueurs (20 caractères). Serveur vide : adresse par défaut. Tab : changer de champ.", L"Nickname visible to other players (20 characters). Empty server: default address. Tab: switch field.", L"Apodo visible para otros jugadores (20 caracteres). Servidor vacío: dirección por defecto. Tab: cambiar de campo.", L"Spitzname für andere Spieler sichtbar (20 Zeichen). Leerer Server: Standardadresse. Tab: Feld wechseln.", L"Nickname visibile agli altri giocatori (20 caratteri). Server vuoto: indirizzo predefinito. Tab: cambia campo." },
        { L"Défi envoyé à ", L"Challenge sent to ", L"Desafío enviado a ", L"Herausforderung gesendet an ", L"Sfida inviata a " },
        { L", en attente…", L", waiting…", L", en espera…", L", warte…", L", in attesa…" },
        { L"Jouer en solo en attendant", L"Play solo meanwhile", L"Jugar solo mientras tanto", L"Inzwischen solo spielen", L"Gioca da solo nel frattempo" },
        { L"Se déconnecter", L"Disconnect", L"Desconectarse", L"Trennen", L"Disconnetti" },
        { L"Inscrit au salon : un défi reçu s'affichera ici", L"In the lobby: an incoming challenge will show up here", L"En la sala: un desafío recibido aparecerá aquí", L"In der Lobby: eine Herausforderung wird hier angezeigt", L"In sala: una sfida ricevuta apparirà qui" },
        { L"Défi reçu", L"Challenge received", L"Desafío recibido", L"Herausforderung erhalten", L"Sfida ricevuta" },
        { L" vous propose une partie en ligne.", L" invites you to an online game.", L" le propone una partida en línea.", L" lädt Sie zu einer Online-Partie ein.", L" ti propone una partita in linea." },
        { L"\nSi vous acceptez, la partie en cours contre l'ordinateur sera abandonnée.", L"\nIf you accept, the current game against the computer will be abandoned.", L"\nSi acepta, se abandonará la partida en curso contra el ordenador.", L"\nWenn Sie annehmen, wird die laufende Partie gegen den Computer abgebrochen.", L"\nSe accetti, la partita in corso contro il computer sarà abbandonata." },
        { L"Salon en ligne : ", L"Online lobby: ", L"Sala en línea: ", L"Online-Lobby: ", L"Sala in linea: " },
        { L" vous défie !", L" challenges you!", L" ¡le desafía!", L" fordert Sie heraus!", L" la sfida!" },
        { L"Pas de réponse de ", L"No reply from ", L"Sin respuesta de ", L"Keine Antwort von ", L"Nessuna risposta da " },
        { L"Retour au salon", L"Back to lobby", L"Volver al salón", L"Zurück zur Lobby", L"Torna alla lobby" },
        { L"Coup refusé par le serveur", L"Move rejected by the server", L"Jugada rechazada por el servidor", L"Zug vom Server abgelehnt", L"Mossa rifiutata dal server" },
        { L"Connexion au serveur…", L"Connecting to server…", L"Conectando al servidor…", L"Verbindung zum Server…", L"Connessione al server…" },
        { L"Connexion à la partie en ligne…", L"Connecting to the online game…", L"Conectando a la partida en línea…", L"Verbindung zur Online-Partie…", L"Connessione alla partita online…" },
        { L"Envoi du coup…", L"Sending move…", L"Enviando la jugada…", L"Zug wird gesendet…", L"Invio della mossa…" },
        { L"Connexion impossible : ", L"Connection failed: ", L"Conexión imposible: ", L"Verbindung fehlgeschlagen: ", L"Connessione impossibile: " },
        { L"Partie resynchronisée avec le serveur", L"Game resynchronised with the server", L"Partida resincronizada con el servidor", L"Partie mit dem Server neu synchronisiert", L"Partita risincronizzata con il server" },
        { L" · en ligne", L" · online", L" · en línea", L" · online", L" · online" },
        { L"Partie interrompue", L"Game interrupted", L"Partida interrumpida", L"Partie unterbrochen", L"Partita interrotta" },
        { L"Victoire contre ", L"Victory against ", L"Victoria contra ", L"Sieg gegen ", L"Vittoria contro " },
        { L"Défaite contre ", L"Defeat against ", L"Derrota contra ", L"Niederlage gegen ", L"Sconfitta contro " },
        { L"l'adversaire", L"the opponent", L"el adversario", L"den Gegner", L"l'avversario" },
        { L"Règles du jeu", L"Game rules", L"Reglas del juego", L"Spielregeln", L"Regole del gioco" },
        { L"Win32 + Direct2D", L"Win32 + Direct2D", L"Win32 + Direct2D", L"Win32 + Direct2D", L"Win32 + Direct2D" },
        { L"Qt 6", L"Qt 6", L"Qt 6", L"Qt 6", L"Qt 6" },
        { L" demi-coups.", L" half-moves.", L" medios movimientos.", L" Halbzügen.", L" mezze mosse." },
        { L" · meilleur coup ", L" · best move ", L" · mejor jugada ", L" · bester Zug ", L" · mossa migliore " },
        { L"Prof. ", L"Depth ", L"Prof. ", L"Tiefe ", L"Prof. " },
        { L"Égalité", L"Equal", L"Igualdad", L"Ausgeglichen", L"Parità" },
        { L"terminée · %.1f M pos.", L"done · %.1f M pos.", L"terminada · %.1f M pos.", L"fertig · %.1f M Pos.", L"terminata · %.1f M pos." },
        { L"Durée %02lld:%02lld:%02lld", L"Time %02lld:%02lld:%02lld", L"Duración %02lld:%02lld:%02lld", L"Dauer %02lld:%02lld:%02lld", L"Durata %02lld:%02lld:%02lld" },
        { L"Coup ", L"Move ", L"Jugada ", L"Zug ", L"Mossa " },
        { L"Au tour de ", L"Turn of ", L"Turno de ", L"Am Zug: ", L"Turno di " },
        { L" (défi refusé ou expiré).", L" (challenge declined or expired).", L" (desafío rechazado o caducado).", L" (Herausforderung abgelehnt oder abgelaufen).", L" (sfida rifiutata o scaduta)." },
        { L" a gagné.", L" won.", L" ha ganado.", L" hat gewonnen.", L" ha vinto." },
        { L" a perdu la partie.", L" lost the game.", L" ha perdido la partida.", L" hat die Partie verloren.", L" ha perso la partita." },
        { L" a quitté la partie, ou la connexion a été perdue.", L" left the game, or the connection was lost.", L" abandonó la partida o se perdió la conexión.", L" hat die Partie verlassen, oder die Verbindung ist abgebrochen.", L" ha lasciato la partita, oppure la connessione è stata persa." },
        { L" pour les Blancs", L" for White", L" para las blancas", L" für Weiß", L" per il Bianco" },
        { L" pour les Noirs", L" for Black", L" para las negras", L" für Schwarz", L" per il Nero" },
        { L"&Annuler le dernier coup\tCtrl+Z", L"&Undo last move\tCtrl+Z", L"&Deshacer la última jugada\tCtrl+Z", L"Letzten Zug &rückgängig\tCtrl+Z", L"&Annulla l'ultima mossa\tCtrl+Z" },
        { L"&Copier la partie (PGN)\tCtrl+Maj+C", L"&Copy game (PGN)\tCtrl+Shift+C", L"&Copiar la partida (PGN)\tCtrl+Mayús+C", L"Partie &kopieren (PGN)\tStrg+Umschalt+C", L"&Copia la partita (PGN)\tCtrl+Maiusc+C" },
        { L"&Couleur de l'échiquier", L"&Board colour", L"&Color del tablero", L"Brett&farbe", L"&Colore della scacchiera" },
        { L"&Promotion automatique en dame", L"Auto-&promote to queen", L"&Promoción automática a dama", L"Automatische Umwandlung in &Dame", L"&Promozione automatica a donna" },
        { L"&Retourner l'échiquier (nouvelle partie)\tCtrl+R", L"&Flip board (new game)\tCtrl+R", L"&Girar el tablero (nueva partida)\tCtrl+R", L"Brett &drehen (neue Partie)\tStrg+R", L"&Ruota la scacchiera (nuova partita)\tCtrl+R" },
        { L"50 coups de chaque côté sans prise ni mouvement de pion.", L"50 moves by each side without a capture or pawn move.", L"50 jugadas por bando sin captura ni movimiento de peón.", L"50 Züge je Seite ohne Schlagen oder Bauernzug.", L"50 mosse per parte senza catture né mosse di pedone." },
        { L"Afficher les &coordonnées", L"Show &coordinates", L"Mostrar &coordenadas", L"&Koordinaten anzeigen", L"Mostra le &coordinate" },
        { L"Afficher les coordonnées", L"Show coordinates", L"Mostrar coordenadas", L"Koordinaten anzeigen", L"Mostra le coordinate" },
        { L"Aucun autre joueur pour l'instant. Les versions web et Android jouent aussi sur ce serveur.", L"No other players yet. The web and Android versions also play on this server.", L"Todavía no hay otros jugadores. Las versiones web y Android también juegan en este servidor.", L"Noch keine anderen Spieler. Die Web- und Android-Version spielen ebenfalls auf diesem Server.", L"Nessun altro giocatore per ora. Anche le versioni web e Android giocano su questo server." },
        { L"Bois", L"Wood", L"Madera", L"Holz", L"Legno" },
        { L"Brun", L"Brown", L"Marrón", L"Braun", L"Marrone" },
        { L"Couleur de l'échiquier", L"Board colour", L"Color del tablero", L"Brettfarbe", L"Colore della scacchiera" },
        { L"De Débutant à Avancé (environ 3 s par coup, jusqu'à 10 s)", L"From Beginner to Advanced (about 3 s per move, up to 10 s)", L"De Principiante a Avanzado (unos 3 s por jugada, hasta 10 s)", L"Von Anfänger bis Fortgeschritten (etwa 3 s pro Zug, bis zu 10 s)", L"Da Principiante ad Avanzato (circa 3 s per mossa, fino a 10 s)" },
        { L"Dernier coup de l'adversaire : ", L"Opponent's last move: ", L"Última jugada del rival: ", L"Letzter Zug des Gegners: ", L"Ultima mossa dell'avversario: " },
        { L"Dernier coup de l'ordinateur : ", L"Computer's last move: ", L"Última jugada del ordenador: ", L"Letzter Zug des Computers: ", L"Ultima mossa del computer: " },
        { L"Défi impossible : ", L"Challenge failed: ", L"Desafío imposible: ", L"Herausforderung nicht möglich: ", L"Sfida impossibile: " },
        { L"En attente du coup de l'ordinateur", L"Waiting for the computer's move", L"Esperando la jugada del ordenador", L"Warten auf den Zug des Computers", L"In attesa della mossa del computer" },
        { L"Envoi du défi à ", L"Sending challenge to ", L"Enviando desafío a ", L"Herausforderung wird gesendet an ", L"Invio della sfida a " },
        { L"Faire jouer l'ordinateur &maintenant\tCtrl+Entrée", L"Make the computer &move now\tCtrl+Enter", L"Hacer que el ordenador juegue &ya\tCtrl+Intro", L"Computer &jetzt ziehen lassen\tStrg+Eingabe", L"Fai giocare il computer &subito\tCtrl+Invio" },
        { L"Gris", L"Grey", L"Gris", L"Grau", L"Grigio" },
        { L"Jeu en ligne : même serveur que la version web et l'application Android.", L"Online play: same server as the web version and the Android app.", L"Juego en línea: el mismo servidor que la versión web y la aplicación Android.", L"Online-Spiel: derselbe Server wie die Web-Version und die Android-App.", L"Gioco online: stesso server della versione web e dell'app Android." },
        { L"L'ordinateur joue", L"The computer is moving", L"El ordenador juega", L"Der Computer zieht", L"Il computer muove" },
        { L"L'ordinateur réfléchit…", L"The computer is thinking…", L"El ordenador está pensando…", L"Der Computer denkt nach…", L"Il computer sta pensando…" },
        { L"L'ordinateur réfléchit… (Avancé : environ 3 s, jusqu'à 10 s — Ctrl+Entrée pour le faire jouer tout de suite)", L"The computer is thinking… (Advanced: about 3 s, up to 10 s — Ctrl+Enter to make it move now)", L"El ordenador está pensando… (Avanzado: unos 3 s, hasta 10 s — Ctrl+Intro para que juegue ya)", L"Der Computer denkt nach… (Fortgeschritten: etwa 3 s, bis zu 10 s — Strg+Eingabe, um sofort zu ziehen)", L"Il computer sta pensando… (Avanzato: circa 3 s, fino a 10 s — Ctrl+Invio per farlo muovere subito)" },
        { L"La même position est apparue plusieurs fois.", L"The same position occurred several times.", L"La misma posición se ha repetido varias veces.", L"Dieselbe Stellung ist mehrmals aufgetreten.", L"La stessa posizione si è ripetuta più volte." },
        { L"La partie n'existe plus sur le serveur.", L"The game no longer exists on the server.", L"La partida ya no existe en el servidor.", L"Die Partie existiert nicht mehr auf dem Server.", L"La partita non esiste più sul server." },
        { L"Le camp au trait n'a aucun coup légal mais n'est pas en échec.", L"The side to move has no legal move but is not in check.", L"El bando al que le toca jugar no tiene jugadas legales pero no está en jaque.", L"Die Seite am Zug hat keinen legalen Zug, steht aber nicht im Schach.", L"Il giocatore al tratto non ha mosse legali ma non è sotto scacco." },
        { L"Le presse-papiers ne contient pas de position FEN valide", L"The clipboard does not contain a valid FEN position", L"El portapapeles no contiene una posición FEN válida", L"Die Zwischenablage enthält keine gültige FEN-Stellung", L"Gli appunti non contengono una posizione FEN valida" },
        { L"Le roi adverse ne peut plus échapper à l'échec.", L"The opposing king can no longer escape check.", L"El rey rival ya no puede escapar del jaque.", L"Der gegnerische König kann dem Schach nicht mehr entkommen.", L"Il re avversario non può più sfuggire allo scacco." },
        { L"Les Blancs ont gagné", L"White won", L"Ganan las blancas", L"Weiß hat gewonnen", L"Ha vinto il Bianco" },
        { L"Les Noirs ont gagné", L"Black won", L"Ganan las negras", L"Schwarz hat gewonnen", L"Ha vinto il Nero" },
        { L"Mat en ", L"Mate in ", L"Mate en ", L"Matt in ", L"Matto in " },
        { L"Matériel insuffisant : aucun camp ne peut plus mater.", L"Insufficient material: neither side can checkmate.", L"Material insuficiente: ningún bando puede dar mate.", L"Ungenügendes Material: keine Seite kann mehr mattsetzen.", L"Materiale insufficiente: nessuno dei due può dare matto." },
        { L"Moteur C++ : bitboards magiques, recherche alpha-bêta avec table de transposition, quiescence, ", L"C++ engine: magic bitboards, alpha-beta search with transposition table, quiescence, ", L"Motor C++: bitboards mágicos, búsqueda alfa-beta con tabla de transposición, quiescencia, ", L"C++-Engine: magische Bitboards, Alpha-Beta-Suche mit Transpositionstabelle, Ruhesuche, ", L"Motore C++: bitboard magici, ricerca alfa-beta con tabella di trasposizione, quiescenza, " },
        { L"évaluation par réseau de neurones NNUE, bibliothèque d'ouvertures. Interface ", L"NNUE neural-network evaluation, opening book. Interface: ", L"evaluación por red neuronal NNUE, libro de aperturas. Interfaz: ", L"Bewertung durch neuronales NNUE-Netz, Eröffnungsbuch. Oberfläche: ", L"valutazione con rete neurale NNUE, libro di aperture. Interfaccia: " },
        { L"Nulle : matériel insuffisant", L"Draw: insufficient material", L"Tablas: material insuficiente", L"Remis: ungenügendes Material", L"Patta: materiale insufficiente" },
        { L"Nulle par la règle des 50 coups", L"Draw by the 50-move rule", L"Tablas por la regla de los 50 movimientos", L"Remis nach der 50-Züge-Regel", L"Patta per la regola delle 50 mosse" },
        { L"Nulle par triple répétition", L"Draw by threefold repetition", L"Tablas por triple repetición", L"Remis durch dreifache Wiederholung", L"Patta per triplice ripetizione" },
        { L"Nulle réclamée…", L"Draw claimed…", L"Tablas reclamadas…", L"Remis beansprucht…", L"Patta richiesta…" },
        { L"Ordinateur", L"Computer", L"Ordenador", L"Computer", L"Computer" },
        { L"Partie abandonnée", L"Game resigned", L"Partida abandonada", L"Partie aufgegeben", L"Partita abbandonata" },
        { L"Partie copiée dans le presse-papiers (PGN)", L"Game copied to the clipboard (PGN)", L"Partida copiada al portapapeles (PGN)", L"Partie in die Zwischenablage kopiert (PGN)", L"Partita copiata negli appunti (PGN)" },
        { L"Partie en ligne : vous avez les Blancs", L"Online game: you play White", L"Partida en línea: juegas con blancas", L"Online-Partie: Sie spielen Weiß", L"Partita online: giochi con il Bianco" },
        { L"Partie en ligne : vous avez les Noirs", L"Online game: you play Black", L"Partida en línea: juegas con negras", L"Online-Partie: Sie spielen Schwarz", L"Partita online: giochi con il Nero" },
        { L"Partie nulle contre ", L"Draw against ", L"Tablas contra ", L"Remis gegen ", L"Patta contro " },
        { L"Partie terminée", L"Game over", L"Partida terminada", L"Partie beendet", L"Partita terminata" },
        { L"Pat : partie nulle", L"Stalemate: draw", L"Ahogado: tablas", L"Patt: Remis", L"Stallo: patta" },
        { L"Position copiée dans le presse-papiers (FEN)", L"Position copied to the clipboard (FEN)", L"Posición copiada al portapapeles (FEN)", L"Stellung in die Zwischenablage kopiert (FEN)", L"Posizione copiata negli appunti (FEN)" },
        { L"Promotion automatique en dame", L"Auto-promote to queen", L"Promoción automática a dama", L"Automatische Umwandlung in Dame", L"Promozione automatica a donna" },
        { L"Retourner l'échiquier", L"Flip board", L"Girar el tablero", L"Brett drehen", L"Ruota la scacchiera" },
        { L"Réclamer la nu&lle", L"Claim a dra&w", L"Reclamar &tablas", L"&Remis beanspruchen", L"Richiedi la pa&tta" },
        { L"Réclamer la nulle", L"Claim draw", L"Reclamar tablas", L"Remis beanspruchen", L"Richiedi patta" },
        { L"Serveur de la version web · règles de la FIDE", L"Web version server · FIDE rules", L"Servidor de la versión web · reglas de la FIDE", L"Server der Web-Version · FIDE-Regeln", L"Server della versione web · regole FIDE" },
        { L"Votre roi est en échec : parez l'échec", L"Your king is in check: get out of check", L"Tu rey está en jaque: evita el jaque", L"Ihr König steht im Schach: Schach abwehren", L"Il tuo re è sotto scacco: para lo scacco" },
        { L"Votre roi ne peut plus échapper à l'échec : l'ordinateur a gagné.", L"Your king can no longer escape check: the computer won.", L"Tu rey ya no puede escapar del jaque: ha ganado el ordenador.", L"Ihr König kann dem Schach nicht mehr entkommen: Der Computer hat gewonnen.", L"Il tuo re non può più sfuggire allo scacco: ha vinto il computer." },
        { L"Vous allez jouer les Noirs : l'ordinateur prend les Blancs et joue le premier coup. La partie en cours sera abandonnée.", L"You will play Black: the computer takes White and moves first. The current game will be abandoned.", L"Jugarás con negras: el ordenador toma las blancas y juega primero. La partida en curso se abandonará.", L"Sie spielen Schwarz: Der Computer übernimmt Weiß und zieht zuerst. Die laufende Partie wird abgebrochen.", L"Giocherai con il Nero: il computer prende il Bianco e muove per primo. La partita in corso sarà abbandonata." },
        { L"Vous avez abandonné la partie", L"You resigned the game", L"Has abandonado la partida", L"Sie haben die Partie aufgegeben", L"Hai abbandonato la partita" },
        { L"Vous avez perdu la partie.", L"You lost the game.", L"Has perdido la partida.", L"Sie haben die Partie verloren.", L"Hai perso la partita." },
        { L"Vous avez quitté la partie en ligne.", L"You left the online game.", L"Has salido de la partida en línea.", L"Sie haben die Online-Partie verlassen.", L"Hai lasciato la partita online." },
        { L"Vous quitterez la partie en ligne, qui sera comptée perdue.", L"You will leave the online game, which will count as lost.", L"Saldrás de la partida en línea, que contará como perdida.", L"Sie verlassen die Online-Partie, die als verloren gewertet wird.", L"Lascerai la partita online, che sarà considerata persa." },
        { L"notation algébrique", L"algebraic notation", L"notación algebraica", L"algebraische Notation", L"notazione algebrica" },
        { L"À &propos d'Échecs", L"&About Chess", L"&Acerca de Ajedrez", L"Ü&ber Schach", L"&Informazioni su Scacchi" },
        { L"À propos d'Échecs", L"About Chess", L"Acerca de Ajedrez", L"Über Schach", L"Informazioni su Scacchi" },
        { L"À vous de jouer — vous pouvez réclamer la nulle", L"Your move — you can claim a draw", L"Te toca — puedes reclamar tablas", L"Sie sind am Zug — Sie können Remis beanspruchen", L"Tocca a te — puoi richiedere la patta" },
        { L"Échec ! À vous de jouer", L"Check! Your move", L"¡Jaque! Te toca", L"Schach! Sie sind am Zug", L"Scacco! Tocca a te" },
        { L"Échec et mat", L"Checkmate", L"Jaque mate", L"Schachmatt", L"Scacco matto" },
        { L"Échec et mat ! Vous avez gagné la partie", L"Checkmate! You won the game", L"¡Jaque mate! Has ganado la partida", L"Schachmatt! Sie haben die Partie gewonnen", L"Scacco matto! Hai vinto la partita" },
        { L"Échec et mat : ", L"Checkmate: ", L"Jaque mate: ", L"Schachmatt: ", L"Scacco matto: " },
        { L"Échec et mat : l'ordinateur a gagné", L"Checkmate: the computer won", L"Jaque mate: ha ganado el ordenador", L"Schachmatt: Der Computer hat gewonnen", L"Scacco matto: ha vinto il computer" },
        { L"Échec et mat : vous avez gagné.", L"Checkmate: you won.", L"Jaque mate: has ganado.", L"Schachmatt: Sie haben gewonnen.", L"Scacco matto: hai vinto." },
        { L"Échec et mat : vous avez perdu", L"Checkmate: you lost", L"Jaque mate: has perdido", L"Schachmatt: Sie haben verloren", L"Scacco matto: hai perso" },
        { L"Échec et mat, vous avez gagné ! \U0001F389", L"Checkmate, you won! \U0001F389", L"¡Jaque mate, has ganado! \U0001F389", L"Schachmatt, Sie haben gewonnen! \U0001F389", L"Scacco matto, hai vinto! \U0001F389" },
        { L"Impossible d'initialiser Direct2D.", L"Unable to initialize Direct2D.", L"No se puede inicializar Direct2D.", L"Direct2D konnte nicht initialisiert werden.", L"Impossibile inizializzare Direct2D." },
        { L"Échecs", L"Chess", L"Ajedrez", L"Schach", L"Scacchi" },
        { L"Échecs (règles de la FIDE). Les Blancs commencent. Vous jouez les Blancs ; « Retourner l'échiquier » (Ctrl+R) lance une nouvelle partie avec les Noirs.\n\n", L"Chess (FIDE rules). White moves first. You play White; \"Flip board\" (Ctrl+R) starts a new game with Black.\n\n", L"Ajedrez (reglas de la FIDE). Empiezan las blancas. Juegas con blancas; «Girar el tablero» (Ctrl+R) inicia una nueva partida con negras.\n\n", L"Schach (FIDE-Regeln). Weiß beginnt. Sie spielen Weiß; „Brett drehen“ (Strg+R) startet eine neue Partie mit Schwarz.\n\n", L"Scacchi (regole FIDE). Muove per primo il Bianco. Giochi con il Bianco; «Ruota la scacchiera» (Ctrl+R) avvia una nuova partita con il Nero.\n\n" },
        { L"Échecs pour Linux", L"Chess for Linux", L"Ajedrez para Linux", L"Schach für Linux", L"Scacchi per Linux" },
        { L"Échecs pour Windows 11", L"Chess for Windows 11", L"Ajedrez para Windows 11", L"Schach für Windows 11", L"Scacchi per Windows 11" },
        { L"Échiquier et aides", L"Board and aids", L"Tablero y ayudas", L"Brett und Hilfen", L"Scacchiera e aiuti" },
        { L"• Cliquez une pièce, puis l'une des cases marquées en vert (un anneau signale une prise).\n", L"• Click a piece, then one of the squares marked in green (a ring marks a capture).\n", L"• Haz clic en una pieza y luego en una de las casillas marcadas en verde (un anillo indica una captura).\n", L"• Klicken Sie eine Figur an, dann eines der grün markierten Felder (ein Ring zeigt einen Schlagzug).\n", L"• Clicca un pezzo, poi una delle case segnate in verde (un anello indica una presa).\n" },
        { L"• En ligne, le serveur arbitre la partie ; la triple répétition et les 50 coups se réclament avec « Réclamer la nulle ».", L"• Online, the server referees the game; threefold repetition and the 50-move rule are claimed with \"Claim draw\".", L"• En línea, el servidor arbitra la partida; la triple repetición y los 50 movimientos se reclaman con «Reclamar tablas».", L"• Online leitet der Server die Partie; dreifache Wiederholung und 50-Züge-Regel werden mit „Remis beanspruchen“ geltend gemacht.", L"• Online, il server arbitra la partita; triplice ripetizione e regola delle 50 mosse si richiedono con «Richiedi patta»." },
        { L"• Le mat gagne la partie. Pat, triple répétition, règle des 50 coups et matériel insuffisant donnent la nulle.\n", L"• Checkmate wins the game. Stalemate, threefold repetition, the 50-move rule and insufficient material are draws.\n", L"• El mate gana la partida. Ahogado, triple repetición, regla de los 50 movimientos y material insuficiente son tablas.\n", L"• Matt gewinnt die Partie. Patt, dreifache Wiederholung, 50-Züge-Regel und ungenügendes Material ergeben Remis.\n", L"• Lo scacco matto vince la partita. Stallo, triplice ripetizione, regola delle 50 mosse e materiale insufficiente danno patta.\n" },
        { L"• Roque : déplacez le roi de deux cases vers la tour. Prise en passant et promotion sont prises en charge.\n", L"• Castling: move the king two squares towards the rook. En passant and promotion are supported.\n", L"• Enroque: mueve el rey dos casillas hacia la torre. La captura al paso y la promoción están disponibles.\n", L"• Rochade: den König zwei Felder Richtung Turm ziehen. En passant und Umwandlung werden unterstützt.\n", L"• Arrocco: muovi il re di due case verso la torre. Presa en passant e promozione sono supportate.\n" },
    };
    static Dict* dictPtr = nullptr;
    if (!dictPtr) {
        static Dict d;
        d.reserve(sizeof(rows) / sizeof(rows[0]));
        for (const auto& r : rows) {
            Entry e;
            e.en = r.en; e.es = r.es; e.de = r.de; e.it = r.it;
            d.emplace(r.key, e);
        }
        dictPtr = &d;
    }
    return *dictPtr;
}

// Clé avec contexte (« Annuler#dialogue ») : un même mot français, deux traductions selon
// l'usage (annuler un coup / fermer une fenêtre). En français, on affiche la partie avant « # ».
const wchar_t* frenchText(const wchar_t* key) {
    const wchar_t* hash = std::wcschr(key, L'#');
    if (!hash) return key;
    static std::mutex m;
    static std::unordered_map<const wchar_t*, std::wstring> stripped;   // pointeurs stables
    std::lock_guard<std::mutex> lock(m);
    auto it = stripped.find(key);
    if (it == stripped.end()) it = stripped.emplace(key, std::wstring(key, hash)).first;
    return it->second.c_str();
}

const wchar_t* lookup(const wchar_t* key, Language lang) {
    if (lang == Language::French) return frenchText(key);
    const auto& dict = dictionary();
    auto it = dict.find(key);
    if (it == dict.end()) return frenchText(key); // fallback: original French
    const Entry& e = it->second;
    switch (lang) {
        case Language::English: return e.en ? e.en : key;
        case Language::Spanish: return e.es ? e.es : (e.en ? e.en : key);
        case Language::German:  return e.de ? e.de : (e.en ? e.en : key);
        case Language::Italian: return e.it ? e.it : (e.en ? e.en : key);
        default:                return e.en ? e.en : key;
    }
}

}  // namespace

// ---------------------------------------------------------------------------
void setLanguagePreference(int pref) {
    if (pref < 0 || pref >= int(Language::Count)) pref = 0;
    g_pref = Language(pref);
    if (g_pref == Language::System)
        g_current = detectSystemLanguage();
    else
        g_current = g_pref;
}

Language currentLanguage() {
    return g_current;
}

const char* languageCode() {
    switch (g_current) {
        case Language::French:  return "fr";
        case Language::English: return "en";
        case Language::Spanish: return "es";
        case Language::German:  return "de";
        case Language::Italian: return "it";
        default:                return "en";
    }
}

const wchar_t* languageDisplayName(Language lang) {
    switch (lang) {
        case Language::System:  return tr(L"Système");
        case Language::French:  return L"Français";
        case Language::English: return L"English";
        case Language::Spanish: return L"Español";
        case Language::German:  return L"Deutsch";
        case Language::Italian: return L"Italiano";
        default:                return L"English";
    }
}

const wchar_t* tr(const wchar_t* key) {
    if (!key) return L"";
    return lookup(key, g_current);
}

std::wstring trw(const wchar_t* key) {
    return tr(key);
}

// Détection de la langue du système : propre à chaque plateforme
//   Windows : langue de l'interface (windows/src/WinMain.cpp)
//   Linux   : LANGUAGE, LC_ALL, LC_MESSAGES puis LANG (linux/src/QtMain.cpp, via langue_posix.h)
Language detectSystemLanguagePlatform();
Language detectSystemLanguage() { return detectSystemLanguagePlatform(); }

}  // namespace ui
