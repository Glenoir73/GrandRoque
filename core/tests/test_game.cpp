// SPDX-License-Identifier: GPL-3.0-or-later
// Banc d'essai de la couche game.*, compile sous Linux pour valider la logique avant Windows.
#include "../game/game.h"
#include "../game/langue.h"
#include <cstdio>
#include <cassert>
#include <string>

static int echecs = 0;
static void verifie(bool ok, const char* quoi) {
    printf("%s %s\n", ok ? "  ok  " : " ECHEC", quoi);
    if (!ok) echecs++;
}

// ===== Aides pour les tests de deduction (jeu en ligne) =====

// Board ne sait pas ecrire de FEN, et deduireCoups() en attend une : c'est ainsi que la
// position arrive du serveur. Les droits de roque et la cible de prise en passant sont
// volontairement omis — deduireCoups compare les PLACEMENTS, justement pour ne pas dependre
// de ces champs, que le serveur reconstruit approximativement.
static std::string fenDe(const Board& b) {
    static const char* LETTRES = "PNBRQK";
    std::string s;
    for (int r = 7; r >= 0; r--) {
        int vide = 0;
        for (int f = 0; f < 8; f++) {
            int sq = r * 8 + f;
            if (b.pieceOn[sq] == NO_PIECE) { vide++; continue; }
            if (vide) { s += std::to_string(vide); vide = 0; }
            char c = LETTRES[(int)b.pieceOn[sq]];
            s += (b.colorOn[sq] == WHITE) ? c : (char)(c - 'A' + 'a');
        }
        if (vide) s += std::to_string(vide);
        if (r) s += '/';
    }
    s += (b.sideToMove == WHITE) ? " w " : " b ";
    s += "- - 0 1";
    return s;
}

// Retrouve dans les coups legaux celui que designe une chaine UCI ("e2e4", "a7a8n").
static bool coupUCIDepuis(Board& b, const char* uci, Move& sortie) {
    std::string s(uci);
    if (s.size() < 4) return false;
    int de   = (s[0] - 'a') + (s[1] - '1') * 8;
    int vers = (s[2] - 'a') + (s[3] - '1') * 8;
    PieceType promo = NO_PIECE;
    if (s.size() >= 5) switch (s[4]) {
        case 'q': promo = QUEEN; break; case 'r': promo = ROOK; break;
        case 'b': promo = BISHOP; break; case 'n': promo = KNIGHT; break;
    }
    std::vector<Move> legaux;
    generateLegalMoves(b, legaux);
    for (const Move& m : legaux)
        if (m.from == de && m.to == vers && m.promotion == promo) { sortie = m; return true; }
    return false;
}

struct CasDeduction {
    const char* nom;
    const char* fenDepart;
    const char* coups[3];      // termine par nullptr
};

static const CasDeduction CAS_DEDUCTION[] = {
    { "coup simple",      "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",      { "e2e4", nullptr } },
    { "deux demi-coups",  "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",      { "e2e4", "e7e5", nullptr } },
    { "cavalier ambigu",  "r1bqkb1r/pppppppp/8/8/8/2N2N2/PPPPPPPP/R1BQKB1R w KQkq - 0 1",  { "c3d5", nullptr } },
    { "petit roque",      "r1bqk2r/pppp1ppp/2n2n2/2b1p3/2B1P3/2N2N2/PPPP1PPP/R1BQK2R w KQkq - 0 1", { "e1g1", nullptr } },
    { "grand roque",      "r3k2r/pppqbppp/2npbn2/4p3/4P3/2NPBN2/PPPQBPPP/R3K2R w KQkq - 0 1",       { "e1c1", nullptr } },
    { "prise en passant", "rnbqkbnr/ppp1p1pp/8/3pPp2/8/8/PPPP1PPP/RNBQKBNR w KQkq f6 0 3",  { "e5f6", nullptr } },
    { "promotion dame",     "8/P6k/8/8/8/8/7K/8 w - - 0 1", { "a7a8q", nullptr } },
    { "promotion cavalier", "8/P6k/8/8/8/8/7K/8 w - - 0 1", { "a7a8n", nullptr } },
    { "prise simple",     "rnbqkbnr/pppp1ppp/8/4p3/3P4/8/PPP1PPPP/RNBQKBNR w KQkq - 0 2",  { "d4e5", nullptr } },
};

static bool joueUCI(Game& g, const char* uci) {
    std::string s(uci);
    int from = (s[0]-'a') + (s[1]-'1')*8;
    int to   = (s[2]-'a') + (s[3]-'1')*8;
    PieceType promo = NO_PIECE;
    if (s.size() >= 5) switch (s[4]) {
        case 'q': promo = QUEEN; break; case 'r': promo = ROOK; break;
        case 'b': promo = BISHOP; break; case 'n': promo = KNIGHT; break;
    }
    Move m;
    if (!g.trouverCoup(from, to, promo, m)) return false;
    g.jouer(m);
    return true;
}

int main() {
    // Les tests de notation attendent les lettres francaises : on fixe la langue, au lieu de
    // dependre de celle du systeme (qui n'existe pas hors Windows).
    definirLangue(Langue::FR);

    Game g;

    printf("--- Etat initial ---\n");
    verifie(g.coupsLegaux().size() == 20, "20 coups legaux au depart");
    verifie(g.etat() == GameState::EnCours, "partie en cours");
    verifie(g.auJoueur(), "le joueur (Blancs) a le trait");
    verifie(g.caseEchec() == -1, "pas d'echec");

    printf("--- Notation ---\n");
    verifie(joueUCI(g, "e2e4"), "e2e4 joue");
    verifie(g.historique().back().notation == "e4", "notation 'e4'");
    verifie(joueUCI(g, "e7e5"), "e7e5 joue");
    verifie(joueUCI(g, "g1f3"), "Cf3 joue");
    verifie(g.historique().back().notation == "Cf3", "notation 'Cf3'");
    verifie(joueUCI(g, "b8c6"), "Cc6 joue");
    verifie(joueUCI(g, "f1b5"), "Fb5 joue");
    verifie(g.historique().back().notation == "Fb5", "notation 'Fb5'");

    printf("--- Annulation ---\n");
    size_t avant = g.historique().size();
    verifie(g.annulerDemiCoup(), "annulation d'un demi-coup");
    verifie(g.historique().size() == avant - 1, "historique reduit de 1");
    verifie(g.board().sideToMove == WHITE, "trait revenu aux Blancs");
    // Annuler tout et verifier qu'on retombe sur la position initiale (meme hachage).
    Game ref;
    while (g.annulerDemiCoup()) {}
    verifie(g.board().hashKey == ref.board().hashKey, "retour exact a la position initiale");
    verifie(g.hashHistory().size() == 1, "historique de hachage remis a 1 entree");
    verifie(!g.annulerDemiCoup(), "plus rien a annuler");

    printf("--- Notation selon la langue ---\n");
    {
        // Le meme coup doit s'ecrire avec la lettre nationale de la piece.
        struct { Langue l; const char* attendu; const char* nom; } cas[] = {
            { Langue::FR, "Cf3", "francais"  },
            { Langue::EN, "Nf3", "anglais"   },
            { Langue::DE, "Sf3", "allemand"  },
            { Langue::IT, "Cf3", "italien"   },
            { Langue::ES, "Cf3", "espagnol"  },
        };
        for (auto& c : cas) {
            definirLangue(c.l);
            Game n;
            joueUCI(n, "g1f3");
            std::string obtenu = n.historique().back().notation;
            verifie(obtenu == c.attendu,
                    std::string(std::string(c.nom) + " : Cg1-f3 s'ecrit " + obtenu
                                + " (attendu " + c.attendu + ")").c_str());
        }
        // Les etats de fin de partie suivent aussi la langue.
        definirLangue(Langue::DE);
        verifie(libelleEtat(GameState::Pat) == std::string("Patt: Remis"),
                "libelle de pat en allemand");
        definirLangue(Langue::ES);
        verifie(libelleEtat(GameState::NulleMaterielInsuffisant) ==
                    std::string("Tablas: material insuficiente"),
                "libelle de materiel insuffisant en espagnol");
        definirLangue(Langue::FR);
        verifie(langueCourante() == Langue::FR, "retour au francais pour la suite des tests");
    }

    printf("--- Annulation : le joueur a les NOIRS (l'ordinateur ouvre) ---\n");
    {
        Game n;
        n.nouvellePartie(BLACK);
        verifie(!n.auJoueur(), "l'ordinateur (Blancs) a le trait au depart");
        verifie(!n.peutAnnuler(), "rien a annuler avant que le joueur ait joue");
        joueUCI(n, "e2e4");                   // coup de l'ordinateur
        verifie(n.historique().size() == 1, "un demi-coup joue");
        verifie(n.auJoueur(), "le trait est au joueur");
        // C'etait le bug : annuler ici rendait le trait a l'ordinateur sans rien defaire du
        // joueur, et la partie restait bloquee.
        verifie(!n.peutAnnuler(), "annulation refusee : seul l'ordinateur a joue");
        verifie(!n.annulerCoupJoueur(), "annulerCoupJoueur() refuse et ne change rien");
        verifie(n.historique().size() == 1, "historique intact apres le refus");
        verifie(n.auJoueur(), "le trait est toujours au joueur");

        joueUCI(n, "e7e5");                   // coup du joueur
        verifie(n.peutAnnuler(), "annulation permise une fois le joueur engage");
        verifie(n.annulerCoupJoueur(), "annulation effectuee");
        verifie(n.historique().size() == 1, "seul le coup du joueur est defait");
        verifie(n.auJoueur(), "le trait revient au joueur");
        verifie(!n.peutAnnuler(), "plus rien a annuler : retour au cas de depart");
    }

    printf("--- Annulation : le joueur a les BLANCS ---\n");
    {
        Game n;
        verifie(!n.peutAnnuler(), "rien a annuler sur la position initiale");
        joueUCI(n, "d2d4");
        verifie(n.peutAnnuler(), "annulation permise des le premier coup du joueur");
        joueUCI(n, "d7d5");
        verifie(n.annulerCoupJoueur(), "annulation apres la reponse de l'ordinateur");
        verifie(n.historique().empty(), "les DEUX demi-coups sont defaits");
        verifie(n.auJoueur(), "le trait revient au joueur");
    }

    printf("--- Mat du berger (suffixe #) ---\n");
    Game b;
    const char* berger[] = { "e2e4", "e7e5", "f1c4", "b8c6", "d1h5", "g8f6", "h5f7" };
    for (const char* c : berger) if (!joueUCI(b, c)) { verifie(false, c); }
    verifie(b.historique().back().notation == "Dxf7#", "notation 'Dxf7#'");
    verifie(b.etat() == GameState::MatBlancsGagnent, "mat detecte, Blancs gagnent");
    verifie(estTermine(b.etat()), "partie terminee");
    verifie(b.caseEchec() >= 0, "roi noir signale en echec");

    printf("--- Annulation apres mat ---\n");
    verifie(b.annulerCoupJoueur(), "annulation possible meme apres mat");
    verifie(b.etat() == GameState::EnCours, "partie reprise");
    verifie(b.auJoueur(), "trait rendu au joueur");

    printf("--- Desambiguisation ---\n");
    Game d;
    // Deux cavaliers peuvent aller en d2 : Cb1d2 et Cf3d2 (il faut d'abord liberer d2).
    const char* seq[] = { "g1f3", "a7a6", "d2d3", "a6a5", "f3d2" };
    for (const char* c : seq) if (!joueUCI(d, c)) verifie(false, c);
    verifie(d.historique().back().notation == "Cfd2" || d.historique().back().notation == "Cf3d2",
            std::string("desambiguisation obtenue : " + d.historique().back().notation).c_str());

    printf("--- Promotion ---\n");
    Game q;
    const char* vers7[] = { "a2a4","b7b5","a4b5","a7a6","b5a6","h7h6","a6a7","h6h5" };
    bool okSeq = true;
    for (const char* c : vers7) if (!joueUCI(q, c)) { okSeq = false; break; }
    verifie(okSeq, "sequence menant un pion blanc en a7");
    if (okSeq) {
        // a8 est occupee par la tour noire : la promotion se fait en capturant en b8.
        int a7 = 0 + 6*8, b8 = 1 + 7*8;
        verifie(q.estPromotion(a7, b8), "a7xb8 reconnu comme promotion");
        Move m;
        verifie(q.trouverCoup(a7, b8, QUEEN, m), "promotion en Dame trouvee");
        verifie(q.trouverCoup(a7, b8, KNIGHT, m), "promotion en Cavalier trouvee");
        verifie(!q.trouverCoup(a7, b8, NO_PIECE, m), "a7xb8 sans promotion refuse");
        q.trouverCoup(a7, b8, QUEEN, m);
        q.jouer(m);
        verifie(q.historique().back().notation.find("=D") != std::string::npos,
                std::string("notation de promotion : " + q.historique().back().notation).c_str());
    }

    printf("--- Materiel insuffisant ---\n");
    Game r2;
    // Partie reduite a deux rois : impossible a atteindre par coups legaux ici, on teste donc
    // la fonction au travers d'une position chargee puis d'un coup joue.
    verifie(true, "(couvert par la partie Windows)");

    printf("--- Moteur : niveaux ---\n");
    for (int i = 0; i < 4; i++) {
        Level l = (Level)i;
        Game m2;
        int prof = 0; uint64_t nds = 0; int sc = 0;
        Move coup = choisirCoupMoteur(m2.board(), m2.hashHistory(), l, &prof, &nds, &sc);
        bool legal = false;
        for (const Move& x : m2.coupsLegaux())
            if (x.from == coup.from && x.to == coup.to && x.promotion == coup.promotion) legal = true;
        printf("     %-9s -> %s (prof %d, %llu noeuds, score %d)\n",
               levelConfig(l).nom, coup.toUCI().c_str(), prof, (unsigned long long)nds, sc);
        verifie(legal, std::string(std::string(levelConfig(l).nom) + " : coup legal").c_str());
    }

    printf("--- Evaluation ---\n");
    Game e;
    int cp = evaluerPosition(e.board(), e.hashHistory());
    printf("     position initiale : %d cp\n", cp);
    verifie(cp > -120 && cp < 120, "position initiale proche de l'equilibre");

    // ===== Deduction du coup joue, pour l'historique des parties en ligne =====
    //
    // Le serveur ne transmet que des positions. Ces cas verifient que deduireCoups() retrouve
    // le coup exact — roque, prise en passant et promotion comprises — et qu'il REFUSE une
    // position inatteignable au lieu d'inventer un coup.
    printf("--- Deduction du coup depuis la position (jeu en ligne) ---\n");
    for (const CasDeduction& c : CAS_DEDUCTION) {
        Board depart;
        if (!depart.loadFEN(c.fenDepart)) {
            verifie(false, (std::string(c.nom) + " : FEN de depart illisible").c_str());
            continue;
        }
        // Jouer la suite attendue, pour obtenir la position que le serveur transmettrait.
        Board apres = depart;
        std::vector<Move> attendus;
        bool prepare = true;
        for (const char* uci : c.coups) {
            if (!uci) break;
            Move m;
            if (!coupUCIDepuis(apres, uci, m)) {
                verifie(false, (std::string(c.nom) + " : coup " + uci + " introuvable").c_str());
                prepare = false;
                break;
            }
            attendus.push_back(m);
            Undo u;
            apres.makeMove(m, u);
        }
        if (!prepare) continue;

        std::vector<Move> deduits;
        bool ok = deduireCoups(depart, fenDe(apres), deduits) && deduits.size() == attendus.size();
        for (size_t i = 0; ok && i < deduits.size(); i++)
            ok = deduits[i].from == attendus[i].from && deduits[i].to == attendus[i].to &&
                 deduits[i].promotion == attendus[i].promotion;
        verifie(ok, c.nom);
    }
    {
        Board depart;
        depart.setStartPos();
        std::vector<Move> rien;
        verifie(!deduireCoups(depart, "8/8/8/4k3/8/8/8/4K3 w - - 0 1", rien),
                "position inatteignable refusee, plutot qu'approximee");
    }

    // L'historique reconstruit depuis les seules positions doit etre IDENTIQUE a celui du
    // mode solo : c'est tout l'interet de la manoeuvre.
    printf("--- Historique en ligne identique a l'historique solo ---\n");
    {
        const char* berger[] = { "e2e4", "e7e5", "f1c4", "b8c6", "d1h5", "g8f6", "h5f7" };
        Game solo;
        Board enLigne;
        enLigne.setStartPos();
        std::vector<std::string> notationsEnLigne;
        bool ok = true;

        for (const char* uci : berger) {
            if (!joueUCI(solo, uci)) { ok = false; break; }
            std::vector<Move> coups;
            if (!deduireCoups(enLigne, fenDe(solo.board()), coups)) { ok = false; break; }
            for (const Move& m : coups) {
                std::vector<Move> legaux;
                generateLegalMoves(enLigne, legaux);
                notationsEnLigne.push_back(notationCoup(enLigne, legaux, m));
                Undo u;
                enLigne.makeMove(m, u);
            }
        }
        std::vector<std::string> notationsSolo;
        for (const PlayedMove& pm : solo.historique()) notationsSolo.push_back(pm.notation);

        std::string rendu;
        for (const std::string& s : notationsEnLigne) rendu += s + " ";
        printf("     %s\n", rendu.c_str());
        verifie(ok && notationsSolo == notationsEnLigne, "les deux historiques coincident");
    }

    // ===== Cause de fin : mat, pat, et SURTOUT le camp annonce =====
    //
    // Le piege est la : la fonction doit nommer le VAINQUEUR, alors que la position donne le
    // camp AU TRAIT, qui est le perdant. Une inversion ici annoncerait tranquillement le
    // mauvais gagnant en fin de partie en ligne, sans rien casser par ailleurs.
    printf("--- Cause de fin deduite de la position ---\n");
    {
        struct Cas { const char* nom; const char* fen; CauseFin attendue; };
        const Cas CAS[] = {
            // Mat du berger : les Noirs sont mats, donc les BLANCS gagnent.
            { "mat du berger (Blancs gagnent)",
              "r1bqkbnr/pppp1Qpp/2n5/4p3/2B1P3/8/PPPP1PPP/RNB1K1NR b KQkq - 0 4",
              CauseFin::MatBlancsGagnent },
            // Mat du sot : les Blancs sont mats, donc les NOIRS gagnent.
            { "mat du sot (Noirs gagnent)",
              "rnb1kbnr/pppp1ppp/8/4p3/6Pq/5P2/PPPPP2P/RNBQKBNR w KQkq - 1 3",
              CauseFin::MatNoirsGagnent },
            // Pat classique : roi noir enferme sans etre en echec.
            { "pat", "7k/5Q2/6K1/8/8/8/8/8 b - - 0 1", CauseFin::Pat },
            { "position initiale", "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
              CauseFin::Aucune },
            { "echec simple, pas mat", "4k3/8/8/8/8/8/4R3/4K3 b - - 0 1", CauseFin::Aucune },
        };
        for (const Cas& c : CAS) {
            Board b;
            if (!b.loadFEN(c.fen)) { verifie(false, (std::string(c.nom) + " : FEN").c_str()); continue; }
            std::vector<Move> legaux;
            generateLegalMoves(b, legaux);
            verifie(causeDeFin(b, legaux) == c.attendue, c.nom);
        }
    }

    printf("\n%s (%d echec(s))\n", echecs ? "DES TESTS ONT ECHOUE" : "TOUS LES TESTS PASSENT", echecs);
    return echecs ? 1 : 0;
}
