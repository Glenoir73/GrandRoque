// SPDX-License-Identifier: GPL-3.0-or-later
#include "langue.h"
#include <vector>
#include <cwchar>

// Ordre des colonnes : FR, EN, DE, IT, ES — celui de l'enum Langue.
// Premiere dimension volontairement LAISSEE VIDE : elle est deduite de l'initialiseur.
// Si on ecrivait TABLE[(int)Txt::NB][...], une ligne oubliee serait silencieusement
// remplie de pointeurs nuls et le static_assert plus bas ne verrait rien.
static const char* const TABLE[][(int)Langue::NB] = {
    /* Titre */ {
        "Échecs", "Chess", "Schach", "Scacchi", "Ajedrez" },

    /* AVousBlancs */ {
        "À vous (Blancs)", "Your turn (White)", "Sie sind am Zug (Weiß)",
        "Tocca a te (Bianco)", "Te toca (blancas)" },
    /* AVousNoirs */ {
        "À vous (Noirs)", "Your turn (Black)", "Sie sind am Zug (Schwarz)",
        "Tocca a te (Nero)", "Te toca (negras)" },
    /* SuffixeEchec */ {
        " — échec !", " — check!", " — Schach!", " — scacco!", " — ¡jaque!" },
    /* OrdinateurReflechit */ {
        "L'ordinateur réfléchit", "The computer is thinking", "Der Computer denkt nach",
        "Il computer sta pensando", "El ordenador está pensando" },
    /* TourOrdinateur */ {
        "Au tour de l'ordinateur", "Computer's turn", "Der Computer ist am Zug",
        "Turno del computer", "Turno del ordenador" },

    /* MatBlancs */ {
        "Échec et mat : les Blancs gagnent", "Checkmate: White wins",
        "Schachmatt: Weiß gewinnt", "Scacco matto: vince il Bianco",
        "Jaque mate: ganan las blancas" },
    /* MatNoirs */ {
        "Échec et mat : les Noirs gagnent", "Checkmate: Black wins",
        "Schachmatt: Schwarz gewinnt", "Scacco matto: vince il Nero",
        "Jaque mate: ganan las negras" },
    /* Pat */ {
        "Pat : partie nulle", "Stalemate: draw", "Patt: Remis",
        "Stallo: patta", "Ahogado: tablas" },
    /* NulleRepetition */ {
        "Nulle par triple répétition", "Draw by threefold repetition",
        "Remis durch dreifache Stellungswiederholung", "Patta per triplice ripetizione",
        "Tablas por triple repetición" },
    /* NulleCinquante */ {
        "Nulle par la règle des 50 coups", "Draw by the fifty-move rule",
        "Remis durch die 50-Züge-Regel", "Patta per la regola delle 50 mosse",
        "Tablas por la regla de las 50 jugadas" },
    /* NulleMateriel */ {
        "Nulle : matériel insuffisant", "Draw: insufficient material",
        "Remis: ungenügendes Material", "Patta: materiale insufficiente",
        "Tablas: material insuficiente" },

    /* EvaluationEnCours */ {
        "Évaluation en cours", "Evaluating", "Bewertung läuft",
        "Valutazione in corso", "Evaluando" },
    /* AvantageBlanc */ {
        "Avantage blanc +%.1f", "White ahead +%.1f", "Vorteil Weiß +%.1f",
        "Vantaggio bianco +%.1f", "Ventaja blancas +%.1f" },
    /* AvantageNoir */ {
        "Avantage noir +%.1f", "Black ahead +%.1f", "Vorteil Schwarz +%.1f",
        "Vantaggio nero +%.1f", "Ventaja negras +%.1f" },
    /* Equilibre */ {
        "Position équilibrée", "Even position", "Ausgeglichene Stellung",
        "Posizione equilibrata", "Posición equilibrada" },

    /* Difficulte */ {
        "Difficulté", "Difficulty", "Schwierigkeit", "Difficoltà", "Dificultad" },
    /* NivDebutant */ {
        "Débutant", "Beginner", "Anfänger", "Principiante", "Principiante" },
    /* NivFacile */ {
        "Facile", "Easy", "Leicht", "Facile", "Fácil" },
    /* NivMoyen */ {
        "Moyen", "Medium", "Mittel", "Medio", "Medio" },
    /* NivAvance */ {
        "Avancé", "Advanced", "Fortgeschritten", "Avanzato", "Avanzado" },

    /* ThemeDamier */ {
        "Thème du damier", "Board theme", "Brettdesign",
        "Tema scacchiera", "Tema del tablero" },
    /* ThClassique */ {
        "Classique", "Classic", "Klassisch", "Classico", "Clásico" },
    /* ThBois */ {
        "Bois", "Wood", "Holz", "Legno", "Madera" },
    /* ThBleu */ {
        "Bleu", "Blue", "Blau", "Blu", "Azul" },
    /* ThGris */ {
        "Gris", "Grey", "Grau", "Grigio", "Gris" },

    /* NouvellePartie */ {
        "Nouvelle partie", "New game", "Neue Partie", "Nuova partita", "Partida nueva" },
    /* ChangerCamp */ {
        "Changer de camp", "Switch sides", "Seite wechseln",
        "Cambia colore", "Cambiar de bando" },
    /* AnnulerCoup */ {
        "Annuler le coup", "Undo move", "Zug zurücknehmen",
        "Annulla mossa", "Deshacer jugada" },

    /* AucunCoup */ {
        "Aucun coup joué", "No moves yet", "Noch keine Züge",
        "Nessuna mossa", "Sin jugadas" },
    /* DetailRecherche */ {
        "Profondeur %d  •  %llu nœuds", "Depth %d  •  %llu nodes",
        "Tiefe %d  •  %llu Knoten", "Profondità %d  •  %llu nodi",
        "Profundidad %d  •  %llu nodos" },
    /* CoupDeLivre */ {
        "Coup de la bibliothèque d'ouvertures", "Opening book move",
        "Zug aus der Eröffnungsbibliothek", "Mossa dal libro di aperture",
        "Jugada del libro de aperturas" },

    /* ErreurGraphique */ {
        "Impossible d'initialiser Direct2D ou DirectWrite.",
        "Could not initialise Direct2D or DirectWrite.",
        "Direct2D oder DirectWrite konnte nicht initialisiert werden.",
        "Impossibile inizializzare Direct2D o DirectWrite.",
        "No se ha podido inicializar Direct2D o DirectWrite." },

    // ===== Jeu en ligne =====
    /* JeuEnLigne */ {
        "Jeu en ligne", "Online play", "Online spielen",
        "Gioco online", "Juego en línea" },
    /* JouerEnLigne */ {
        "Jouer en ligne", "Play online", "Online spielen",
        "Gioca online", "Jugar en línea" },
    /* ContreOrdinateur */ {
        "Jouer contre l'ordinateur", "Play the computer", "Gegen den Computer spielen",
        "Gioca contro il computer", "Jugar contra el ordenador" },
    /* VotrePseudo */ {
        "Votre pseudonyme", "Your name", "Ihr Name",
        "Il tuo nome", "Tu nombre" },
    /* SeConnecter */ {
        "Se connecter", "Connect", "Verbinden",
        "Connetti", "Conectar" },
    /* JoueursEnLigne */ {
        "Joueurs en ligne", "Players online", "Spieler online",
        "Giocatori online", "Jugadores conectados" },
    /* PersonneEnLigne */ {
        "Personne d'autre en ligne pour l'instant", "Nobody else online yet", "Noch niemand sonst online",
        "Ancora nessun altro online", "Todavía no hay nadie más" },
    /* Defier */ {
        "Défier", "Challenge", "Herausfordern",
        "Sfida", "Desafiar" },
    /* VousDefie */ {
        "vous défie", "challenges you", "fordert Sie heraus",
        "ti sfida", "te desafía" },
    /* Accepter */ {
        "Accepter", "Accept", "Annehmen",
        "Accetta", "Aceptar" },
    /* Refuser */ {
        "Refuser", "Decline", "Ablehnen",
        "Rifiuta", "Rechazar" },
    /* EnAttenteReponse */ {
        "En attente de la réponse…", "Waiting for an answer…", "Warte auf Antwort…",
        "In attesa di risposta…", "Esperando respuesta…" },
    /* AnnulerDefi */ {
        "Annuler le défi", "Cancel challenge", "Herausforderung abbrechen",
        "Annulla sfida", "Cancelar desafío" },
    /* QuitterLaPartie */ {
        "Quitter la partie", "Leave game", "Partie verlassen",
        "Abbandona partita", "Abandonar partida" },
    /* ReclamerNulle */ {
        "Réclamer la nulle", "Claim a draw", "Remis beanspruchen",
        "Reclama la patta", "Reclamar tablas" },
    /* RetourAuLobby */ {
        "Retour au lobby", "Back to lobby", "Zurück zur Lobby",
        "Torna alla lobby", "Volver a la sala" },
    /* TourAdversaire */ {
        "Au tour de l'adversaire", "Opponent's turn", "Gegner ist am Zug",
        "Turno dell'avversario", "Turno del rival" },
    /* VousGagnez */ {
        "Vous gagnez", "You win", "Sie gewinnen",
        "Hai vinto", "Ganas" },
    /* VousPerdez */ {
        "Vous perdez", "You lose", "Sie verlieren",
        "Hai perso", "Pierdes" },
    /* PartieAbandonnee */ {
        "Partie abandonnée", "Game abandoned", "Partie abgebrochen",
        "Partita abbandonata", "Partida abandonada" },
    /* ConnexionPerdue */ {
        "Connexion au serveur perdue", "Lost connection to the server", "Verbindung zum Server verloren",
        "Connessione al server persa", "Se ha perdido la conexión" },
    /* AdversaireAQuitte */ {
        "Votre adversaire a quitté la partie.", "Your opponent has left the game.", "Ihr Gegner hat die Partie verlassen.",
        "Il tuo avversario ha abbandonato la partita.", "Tu rival ha abandonado la partida." },
    /* PartieTerminee */ {
        "La partie est terminée.", "The game is over.", "Die Partie ist beendet.",
        "La partita è finita.", "La partida ha terminado." },
    /* Fermer */ {
        "Fermer", "Close", "Schließen",
        "Chiudi", "Cerrar" },
    /* AdresseServeur */ {
        "Serveur", "Server", "Server",
        "Server", "Servidor" },
    /* ServeurParDefaut */ {
        "Laisser tel quel pour le serveur habituel.",
        "Leave as is to use the usual server.",
        "Unverändert lassen für den gewohnten Server.",
        "Lascia invariato per il server abituale.",
        "Déjalo tal cual para el servidor habitual." },
};

// Le compilateur verifie lui-meme que la table et l'enumeration restent alignees. Sans ce
// garde-fou, ajouter un identifiant dans langue.h sans sa ligne ici lirait hors des bornes :
// une faute silencieuse, qui ne se manifesterait qu'a l'execution et seulement parfois.
static_assert(sizeof(TABLE) / sizeof(TABLE[0]) == (size_t)Txt::NB,
              "langue.cpp : la table de textes et l'enumeration Txt ont diverge "
              "— il manque (ou il y a en trop) une ligne dans TABLE");

// Lettres de la notation algebrique, indexees par PieceType
// (PAWN, KNIGHT, BISHOP, ROOK, QUEEN, KING). Le pion n'a pas de lettre.
//
// La notation est NATIONALE : le meme coup s'ecrit Cf3 en francais, Nf3 en anglais et Sf3 en
// allemand. L'ignorer rendrait l'historique illisible pour un joueur etranger, alors que c'est
// precisement la partie de l'interface qu'il lira le plus.
static const char* const LETTRES[(int)Langue::NB] = {
    " CFTDR",   // FR : Cavalier, Fou, Tour, Dame, Roi
    " NBRQK",   // EN : kNight, Bishop, Rook, Queen, King
    " SLTDK",   // DE : Springer, Läufer, Turm, Dame, König
    " CATDR",   // IT : Cavallo, Alfiere, Torre, Donna, Re
    " CATDR",   // ES : Caballo, Alfil, Torre, Dama, Rey
};

// Francais par defaut : c'est la langue de developpement du projet, donc celle dont les textes
// sont les plus surs. Sous Windows, main() appelle definirLangue(langueDuSysteme()) au demarrage.
static Langue g_langue = Langue::FR;

void definirLangue(Langue l) {
    if ((int)l >= 0 && (int)l < (int)Langue::NB) g_langue = l;
}

Langue langueCourante() { return g_langue; }

const char* T(Txt id) {
    int i = (int)id;
    if (i < 0 || i >= (int)Txt::NB) return "";
    return TABLE[i][(int)g_langue];
}

char lettreNotation(PieceType pt) {
    if (pt < 0 || pt >= PIECE_NB) return ' ';
    return LETTRES[(int)g_langue][(int)pt];
}

// ===== Detection de la langue du systeme =====

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

static bool correspond(const wchar_t* etiquette, const wchar_t* code) {
    return etiquette[0] == code[0] && etiquette[1] == code[1];
}

Langue langueDuSysteme() {
    // On parcourt la liste ORDONNEE des langues preferees de l'utilisateur, pas seulement la
    // langue de l'interface : un utilisateur suisse peut avoir un Windows en allemand tout en
    // preferant le francais. La premiere langue prise en charge l'emporte.
    ULONG nombre = 0, taille = 0;
    if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &nombre, nullptr, &taille) && taille > 0) {
        std::vector<wchar_t> tampon(taille);
        if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &nombre, tampon.data(), &taille)) {
            // Chaines terminees par un zero, la liste par un zero supplementaire.
            for (const wchar_t* p = tampon.data(); *p; p += wcslen(p) + 1) {
                if (correspond(p, L"fr")) return Langue::FR;
                if (correspond(p, L"en")) return Langue::EN;
                if (correspond(p, L"de")) return Langue::DE;
                if (correspond(p, L"it")) return Langue::IT;
                if (correspond(p, L"es")) return Langue::ES;
            }
        }
    }

    // Repli : la langue de l'interface du systeme.
    switch (PRIMARYLANGID(GetUserDefaultUILanguage())) {
        case LANG_FRENCH:  return Langue::FR;
        case LANG_GERMAN:  return Langue::DE;
        case LANG_ITALIAN: return Langue::IT;
        case LANG_SPANISH: return Langue::ES;
        default:           return Langue::EN;
    }
}
#endif
