// SPDX-License-Identifier: GPL-3.0-or-later
// langue.h — Textes de l'interface en cinq langues, et detection de celle du systeme.
//
// Ce fichier est PORTABLE : les tables de textes et la notation ne dependent d'aucun appel
// Windows, de sorte que la couche de jeu (game.cpp) reste compilable et testable sous Linux.
// Seule langueDuSysteme() est propre a Windows, et elle est isolee derriere un #ifdef.
//
// Les textes sont en UTF-8 et comportent de vrais accents. Le projet est compile avec /utf-8
// et tout passe par une conversion vers UTF-16 a l'affichage : rien ne se perd.
#pragma once
#include "../engine/bitboard.h"

enum class Langue { FR = 0, EN = 1, DE = 2, IT = 3, ES = 4, NB = 5 };

// Identifiants de texte. Les chaines de format (%d, %llu, %.1f) DOIVENT conserver leurs
// marqueurs, dans le meme ordre, dans toutes les langues.
enum class Txt {
    Titre,
    AVousBlancs, AVousNoirs, SuffixeEchec, OrdinateurReflechit, TourOrdinateur,
    MatBlancs, MatNoirs, Pat, NulleRepetition, NulleCinquante, NulleMateriel,
    EvaluationEnCours, AvantageBlanc, AvantageNoir, Equilibre,
    Difficulte, NivDebutant, NivFacile, NivMoyen, NivAvance,
    ThemeDamier, ThClassique, ThBois, ThBleu, ThGris,
    NouvellePartie, ChangerCamp, AnnulerCoup,
    AucunCoup, DetailRecherche, CoupDeLivre,
    ErreurGraphique,

    // Jeu en ligne. AJOUTES A LA FIN volontairement : les ordinaux servent d'index depuis
    // Kotlin (enum Txt dans ChessEngine.kt), donc inserer au milieu les decalerait tous.
    JeuEnLigne, JouerEnLigne, ContreOrdinateur,
    VotrePseudo, SeConnecter, JoueursEnLigne,
    PersonneEnLigne, Defier, VousDefie,
    Accepter, Refuser, EnAttenteReponse,
    AnnulerDefi, QuitterLaPartie, ReclamerNulle,
    RetourAuLobby, TourAdversaire, VousGagnez,
    VousPerdez, PartieAbandonnee, ConnexionPerdue,
    AdversaireAQuitte, PartieTerminee, Fermer,
    AdresseServeur, ServeurParDefaut,

    NB
};

// Texte traduit dans la langue courante. Ne retourne jamais nul.
const char* T(Txt id);

void   definirLangue(Langue l);
Langue langueCourante();

// Lettre de la piece dans la notation algebrique de la langue courante. La notation est
// nationale : un cavalier s'ecrit C en francais, N en anglais, S en allemand. Retourne ' '
// pour le pion, qui ne porte pas de lettre.
char lettreNotation(PieceType pt);

#ifdef _WIN32
// Langue de l'interface du systeme, ou la premiere langue prise en charge dans la liste de
// preferences de l'utilisateur. Retourne EN si aucune ne correspond.
Langue langueDuSysteme();
#endif
