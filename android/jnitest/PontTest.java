// SPDX-License-Identifier: GPL-3.0-or-later
import org.quidam.echecs.ChessEngine;
import java.util.Arrays;

// Test de bout en bout du pont JNI : charge la bibliotheque native, joue une partie, verifie
// que chaque fonction renvoie ce que l'interface Kotlin attendra.
public class PontTest {
    static int echecs = 0;

    static void verifie(boolean ok, String quoi) {
        System.out.println((ok ? "  ok   " : " ECHEC ") + quoi);
        if (!ok) echecs++;
    }

    static int sq(String nom) {           // "e2" -> index LERF
        return (nom.charAt(0) - 'a') + (nom.charAt(1) - '1') * 8;
    }

    public static void main(String[] args) throws Exception {
        ChessEngine e = new ChessEngine();

        System.out.println("--- Initialisation ---");
        e.nativeInit(0);                  // 0 = francais
        e.nativeNewGame(true);
        String plateau = e.nativeBoard();
        verifie(plateau.length() == 64, "plateau de 64 cases");
        verifie(plateau.startsWith("RNBQKBNR"), "premiere rangee blanche : " + plateau.substring(0, 8));
        verifie(plateau.substring(56).equals("rnbqkbnr"), "huitieme rangee noire : " + plateau.substring(56));
        verifie(plateau.substring(16, 48).equals(".".repeat(32)), "centre vide");
        verifie(e.nativeIsPlayerTurn(), "le joueur a le trait");
        verifie(e.nativePlayerIsWhite(), "le joueur a les Blancs");
        verifie(e.nativeStatus() == 0, "partie en cours");
        verifie(e.nativeCheckSquare() == -1, "aucun echec");

        System.out.println("--- Coups legaux ---");
        int[] depuisE2 = e.nativeDestinations(sq("e2"));
        Arrays.sort(depuisE2);
        verifie(depuisE2.length == 2, "le pion e2 a 2 destinations");
        verifie(depuisE2[0] == sq("e3") && depuisE2[1] == sq("e4"), "e3 et e4");
        verifie(e.nativeDestinations(sq("e1")).length == 0, "le roi est bloque");
        verifie(e.nativeDestinations(sq("g1")).length == 2, "le cavalier g1 a 2 destinations");

        System.out.println("--- Jouer ---");
        verifie(!e.nativePlay(sq("e2"), sq("e5"), -1), "coup illegal refuse");
        verifie(e.nativePlay(sq("e2"), sq("e4"), -1), "e2e4 accepte");
        verifie(e.nativeBoard().charAt(sq("e4")) == 'P', "un pion blanc est en e4");
        verifie(e.nativeBoard().charAt(sq("e2")) == '.', "e2 est vide");
        verifie(!e.nativeIsPlayerTurn(), "le trait passe a l'ordinateur");

        int dernier = e.nativeLastMove();
        verifie((dernier & 63) == sq("e2") && ((dernier >> 6) & 63) == sq("e4"),
                "le dernier coup est bien e2-e4");

        System.out.println("--- Le moteur repond ---");
        e.nativeSetLevel(0);              // Debutant : rapide, suffisant pour le test
        long t0 = System.currentTimeMillis();
        int reponse = e.nativeEngineMove();
        long duree = System.currentTimeMillis() - t0;
        verifie(reponse != -1, "le moteur a joue un coup");
        int de = reponse & 63, vers = (reponse >> 6) & 63;
        System.out.println("       coup : " + (char)('a' + de % 8) + (char)('1' + de / 8)
                         + (char)('a' + vers % 8) + (char)('1' + vers / 8)
                         + "  en " + duree + " ms");
        verifie(e.nativeBoard().charAt(vers) != '.', "la piece est arrivee sur la case");
        verifie(e.nativeIsPlayerTurn(), "le trait revient au joueur");

        System.out.println("--- Diagnostics de la recherche ---");
        int profondeur = e.nativeLastDepth();
        long noeuds = e.nativeLastNodes();
        int score = e.nativeLastScore();
        System.out.println("       profondeur " + profondeur + ", " + noeuds
                         + " noeuds, score " + score + " cp");
        // Profondeur ET noeuds a zero signalent un coup de livre : la recherche n'a pas eu
        // lieu, ce qui est legitime en ouverture. Hors de ce cas, les deux doivent etre
        // renseignes — nuls apres une vraie recherche, c'est que le pont ne transmet rien.
        boolean coupDeLivre = (profondeur == 0 && noeuds == 0);
        verifie(coupDeLivre || (profondeur > 0 && noeuds > 0),
                coupDeLivre ? "coup de livre (ni profondeur ni noeuds, attendu)"
                            : "profondeur et noeuds renseignes");
        verifie(noeuds >= 0, "le compte de noeuds passe en long sans deborder");

        System.out.println("--- Notation ---");
        String[] notations = e.nativeNotations();
        verifie(notations.length == 2, "deux demi-coups dans l'historique");
        verifie(notations[0].equals("e4"), "premier coup note 'e4', obtenu '" + notations[0] + "'");
        System.out.println("       historique : " + String.join(" ", notations));

        System.out.println("--- Annulation ---");
        verifie(e.nativeCanUndo(), "annulation possible");
        verifie(e.nativeUndo(), "annulation effectuee");
        verifie(e.nativeNotations().length == 0, "historique vide");
        verifie(e.nativeBoard().equals(plateau), "retour exact a la position initiale");
        verifie(!e.nativeCanUndo(), "plus rien a annuler");

        System.out.println("--- L'ordinateur ouvre (joueur aux Noirs) ---");
        e.nativeNewGame(false);
        verifie(!e.nativeIsPlayerTurn(), "l'ordinateur a le trait");
        verifie(!e.nativePlayerIsWhite(), "le joueur a les Noirs");
        verifie(e.nativeEngineMove() != -1, "l'ordinateur ouvre");
        verifie(e.nativeIsPlayerTurn(), "le trait passe au joueur");
        verifie(!e.nativeCanUndo(), "rien a annuler : seul l'ordinateur a joue");

        System.out.println("--- Textes traduits (table de core/) ---");
        final int TXT_NOUVELLE_PARTIE = 26;   // enum Txt, voir langue.h
        e.nativeInit(0); System.out.println("       FR : " + e.nativeText(TXT_NOUVELLE_PARTIE));
        e.nativeInit(1); System.out.println("       EN : " + e.nativeText(TXT_NOUVELLE_PARTIE));
        e.nativeInit(2); System.out.println("       DE : " + e.nativeText(TXT_NOUVELLE_PARTIE));
        verifie(!e.nativeText(TXT_NOUVELLE_PARTIE).isEmpty(), "les textes remontent du C++");

        System.out.println("--- Accents conserves a travers JNI ---");
        e.nativeInit(0);
        final int TXT_NIV_DEBUTANT = 17;
        String debutant = e.nativeText(TXT_NIV_DEBUTANT);
        System.out.println("       '" + debutant + "'");
        verifie(debutant.equals("Débutant"), "l'UTF-8 traverse JNI intact");

        System.out.println("--- Promotion ---");
        e.nativeInit(0);
        e.nativeNewGame(true);
        String[] sequence = { "a2a4", "b7b5", "a4b5", "a7a6", "b5a6", "h7h6", "a6a7", "h6h5" };
        boolean toutJoue = true;
        for (String c : sequence)
            if (!e.nativePlay(sq(c.substring(0, 2)), sq(c.substring(2, 4)), -1)) toutJoue = false;
        verifie(toutJoue, "sequence menant un pion blanc en a7");
        verifie(e.nativeIsPromotion(sq("a7"), sq("b8")), "a7xb8 reconnu comme promotion");
        verifie(e.nativePlay(sq("a7"), sq("b8"), 4), "promotion en Dame (PieceType 4)");
        verifie(e.nativeBoard().charAt(sq("b8")) == 'Q', "une dame blanche est en b8");

        System.out.println("--- Interruption de la recherche depuis un autre fil ---");
        e.nativeInit(0);
        e.nativeNewGame(true);
        e.nativePlay(sq("e2"), sq("e4"), -1);
        e.nativeSetLevel(3);                       // Avance : budget de 5 secondes
        final long[] dureeRecherche = new long[1];
        Thread chercheur = new Thread(() -> {
            long d = System.currentTimeMillis();
            e.nativeEngineMove();
            dureeRecherche[0] = System.currentTimeMillis() - d;
        });
        long t1 = System.currentTimeMillis();
        chercheur.start();
        Thread.sleep(400);                          // laisser la recherche demarrer
        e.nativeStop();                             // ne doit PAS attendre le mutex
        long reponseStop = System.currentTimeMillis() - t1 - 400;
        chercheur.join(3000);
        verifie(reponseStop < 100,
                "nativeStop rend la main immediatement (" + reponseStop + " ms)");
        verifie(!chercheur.isAlive(), "la recherche s'est bien arretee");
        verifie(dureeRecherche[0] < 2000,
                "recherche interrompue en " + dureeRecherche[0] + " ms au lieu de 5000");
        verifie(e.nativeNotations().length == 2, "le coup trouve avant l'arret est conserve");

        System.out.println("--- Analyse (evaluation et meilleur coup) ---");
        e.nativeNewGame(true);
        final int[] infos = new int[1];
        final String[] derniere = new String[1];
        Object ecouteur = new Object() {
            @SuppressWarnings("unused")
            public void onInfo(int prof, int score, int mat, int coup, String notation, long noeuds, int ms) {
                infos[0]++; derniere[0] = prof + " " + score + " " + notation;
            }
        };
        long ta = System.currentTimeMillis();
        String res = e.nativeAnalyse("", 800, 1, ecouteur);
        verifie(res.split(";").length == 7, "resultat de l'analyse : " + res);
        verifie(infos[0] >= 3, infos[0] + " rapports de profondeur, dernier : " + derniere[0]);
        verifie(System.currentTimeMillis() - ta < 1500, "budget de temps respecte");
        e.nativeSetLanguage(0);
        String mat = e.nativeAnalyse("6k1/5ppp/8/8/8/8/8/R5K1 w - - 0 1", 500, 2, null);
        verifie(mat.endsWith(";Ta8#") && mat.split(";")[2].equals("1"), "mat en 1 trouve et note : " + mat);
        e.nativeSetLanguage(1);
        String mat2 = e.nativeAnalyse("6k1/5ppp/8/8/8/8/8/R5K1 w - - 0 1", 300, 3, null);
        verifie(mat2.endsWith(";Ra8#"), "notation anglaise : " + mat2);
        // Annulation : une analyse d'une minute s'arrete aussitot
        final String[] longue = new String[1];
        Thread t = new Thread(() -> longue[0] = e.nativeAnalyse("", 60000, 4, null));
        long tc = System.currentTimeMillis();
        t.start();
        Thread.sleep(300);
        e.nativeCancelAnalyses(4);
        t.join(3000);
        verifie(!t.isAlive() && System.currentTimeMillis() - tc < 1500, "analyse annulee en " + (System.currentTimeMillis() - tc) + " ms");
        verifie(e.nativeAnalyse("", 60000, 3, null).isEmpty(), "une analyse deja annulee ne demarre pas");
        // Pendant une analyse, la partie reste utilisable (pas de verrou de la partie)
        Thread t2 = new Thread(() -> e.nativeAnalyse("", 60000, 5, null));
        t2.start();
        Thread.sleep(200);
        long tb = System.currentTimeMillis();
        String plateau2 = e.nativeBoard();
        boolean joue = e.nativePlay(sq("d2"), sq("d4"), -1);
        verifie(System.currentTimeMillis() - tb < 100 && joue && plateau2.length() == 64, "jouer pendant l'analyse ne bloque pas");
        e.nativeCancelAnalyses(5);
        t2.join(3000);
        verifie(e.nativeFen().startsWith("rnbqkbnr/pppppppp/8/8/3P4/"), "FEN de la partie : " + e.nativeFen());

        System.out.println();
        System.out.println(echecs == 0 ? "PONT JNI VALIDE (" + 0 + " echec)"
                                       : "DES TESTS ONT ECHOUE (" + echecs + ")");
        System.exit(echecs == 0 ? 0 : 1);
    }
}
