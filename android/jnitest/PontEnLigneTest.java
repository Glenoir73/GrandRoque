// SPDX-License-Identifier: GPL-3.0-or-later
// Test de bout en bout du pont de jeu en ligne, SANS Android.
//
// Rien n'est simulé : le serveur est un vrai api.php sous `php -S`, l'adversaire est le vrai
// binaire du bot, et le client passe par jni_online.cpp — le même code que compilera le NDK.
// Seul le transport diffère d'Android, et encore : OnlineTransport.java a la même signature
// que son pendant Kotlin, c'est le même appel retour JNI qui est éprouvé.
//
// Lancé par run.sh, qui démarre le serveur et le bot puis les coupe à la fin.
import org.quidam.echecs.OnlineEngine;

public class PontEnLigneTest {

    static int echecs = 0;
    static void verifie(boolean ok, String quoi) {
        System.out.println((ok ? "  ok   " : " ECHEC ") + quoi);
        if (!ok) echecs++;
    }

    static int sq(String nom) { return (nom.charAt(0) - 'a') + (nom.charAt(1) - '1') * 8; }
    static String nomCase(int sq) {
        return "" + (char)('a' + sq % 8) + (char)('1' + sq / 8);
    }

    static OnlineEngine e = new OnlineEngine();
    static String[] etat() { return e.nativeOnlineSnapshot(); }
    static int entier(String[] s, int i) {
        try { return Integer.parseInt(s[i]); } catch (Exception x) { return 0; }
    }
    static boolean drapeau(String[] s, int i) { return "1".equals(s[i]); }

    /** Sonde jusqu'à ce que la condition soit vraie, ou rend false au bout du délai. */
    interface Condition { boolean vraie(String[] etat); }
    static String[] attendre(int delaiMs, boolean enPartie, Condition c) throws Exception {
        for (int ecoule = 0; ecoule < delaiMs; ecoule += 300) {
            if (enPartie) e.nativeOnlineRefreshGame(); else e.nativeOnlinePoll();
            String[] s = etat();
            if (c.vraie(s)) return s;
            Thread.sleep(300);
        }
        return null;
    }

    public static void main(String[] args) throws Exception {
        String url = args.length > 0 ? args[0] : "http://127.0.0.1:8099/api.php";
        String pseudoBot = args.length > 1 ? args[1] : "BotTest";

        System.out.println("--- Démarrage et enregistrement ---");
        e.nativeOnlineStart(url);
        verifie(e.nativeOnlineConnect("Android"), "le client s'enregistre à travers le pont");
        String[] s = etat();
        verifie(s.length >= OnlineEngine.NB_CHAMPS, "l'instantané a au moins " + OnlineEngine.NB_CHAMPS + " champs");
        verifie(entier(s, OnlineEngine.PHASE) == OnlineEngine.LOBBY, "phase « lobby »");
        verifie("Android".equals(s[OnlineEngine.PSEUDO]), "le pseudonyme revient du serveur");

        System.out.println("--- Le bot est-il visible ? ---");
        s = attendre(20000, false, (etat) -> {
            for (int i = OnlineEngine.NB_CHAMPS + 1; i < etat.length; i += 2)
                if (pseudoBot.equals(etat[i])) return true;
            return false;
        });
        verifie(s != null, "le bot « " + pseudoBot + " » apparaît dans la liste des joueurs");
        if (s == null) { conclure(); return; }

        String tokenBot = null;
        for (int i = OnlineEngine.NB_CHAMPS; i + 1 < s.length; i += 2)
            if (pseudoBot.equals(s[i + 1])) tokenBot = s[i];
        verifie(tokenBot != null, "son jeton est lisible dans l'instantané");
        if (tokenBot == null) { conclure(); return; }

        System.out.println("--- Défi ---");
        verifie(e.nativeOnlineChallenge(tokenBot), "le défi part vers le bot");
        s = attendre(25000, false, (etat) -> entier(etat, OnlineEngine.PHASE) == OnlineEngine.EN_PARTIE);
        verifie(s != null, "le bot accepte, la partie commence");
        if (s == null) { conclure(); return; }

        e.nativeOnlineRefreshGame();
        s = etat();
        verifie(drapeau(s, OnlineEngine.PARTIE_VALIDE), "l'état de partie est valide");
        verifie(pseudoBot.equals(s[OnlineEngine.ADVERSAIRE]), "l'adversaire est bien le bot");
        verifie(s[OnlineEngine.FEN] != null && !s[OnlineEngine.FEN].isEmpty(), "une FEN est transmise");
        verifie(s[OnlineEngine.PLATEAU].length() == 64, "le plateau fait 64 cases");
        System.out.println("       nous jouons les "
                + (drapeau(s, OnlineEngine.JE_SUIS_BLANC) ? "Blancs" : "Noirs")
                + " — tirage au sort du serveur");

        System.out.println("--- Partie : quatre coups, le bot répondant ---");
        int joues = 0;
        boolean finie = false;
        for (int tour = 0; tour < 4 && !finie; tour++) {
            final int t = tour;
            s = attendre(40000, true, (etat) ->
                    drapeau(etat, OnlineEngine.A_MON_TOUR)
                    || entier(etat, OnlineEngine.ISSUE) != 0);
            if (s == null) { verifie(false, "le bot n'a pas rendu la main"); break; }
            if (entier(s, OnlineEngine.ISSUE) != 0) { finie = true; break; }

            // Première pièce jouable trouvée dans la position : le but est d'éprouver le
            // pont, pas de bien jouer. Les destinations viennent du C++, donc des règles
            // communes — si elles étaient fausses, le serveur refuserait le coup.
            int de = -1, vers = -1;
            String plateau = s[OnlineEngine.PLATEAU];
            boolean blanc = drapeau(s, OnlineEngine.JE_SUIS_BLANC);
            for (int c = 0; c < 64 && vers < 0; c++) {
                char p = plateau.charAt(c);
                if (p == '.' || Character.isUpperCase(p) != blanc) continue;
                int[] dests = e.nativeOnlineDestinations(c);
                if (dests.length > 0) { de = c; vers = dests[0]; }
            }
            verifie(de >= 0, "le pont propose un coup légal depuis la position reçue");
            if (de < 0) break;

            boolean promo = e.nativeOnlineIsPromotion(de, vers);

            // L'APERÇU, qui permet d'afficher le coup sans attendre le réseau. Il doit
            // décrire exactement la position que le serveur renverra ensuite : s'il en
            // différait, le damier sauterait visiblement au rafraîchissement.
            String apercu = e.nativeOnlinePreview(de, vers, promo ? 4 : -1);
            verifie(apercu != null && apercu.length() == 64,
                    "l'aperçu rend une position de 64 cases");

            verifie(e.nativeOnlinePlay(de, vers, promo ? 4 : -1),
                    "le serveur accepte " + nomCase(de) + nomCase(vers));
            joues++;

            // Relire tout de suite : le serveur a appliqué le coup, son plateau doit
            // coïncider avec l'aperçu, case pour case.
            e.nativeOnlineRefreshGame();
            String duServeur = etat()[OnlineEngine.PLATEAU];
            verifie(apercu.equals(duServeur),
                    apercu.equals(duServeur)
                        ? "l'aperçu coïncide avec la position du serveur"
                        : "l'aperçu DIFFÈRE du serveur\n        aperçu  : " + apercu
                          + "\n        serveur : " + duServeur);

            // Et l'aperçu ne doit RIEN avoir changé à l'état du client : il applique le coup
            // puis le défait. Les destinations depuis la case de départ, désormais vide,
            // doivent être vides elles aussi — preuve que la position n'a pas dérivé.
            verifie(e.nativeOnlineDestinations(de).length == 0,
                    "l'aperçu n'a pas altéré la position du client");

            final String avant = s[OnlineEngine.FEN];
            s = attendre(40000, true, (etat) ->
                    (!avant.equals(etat[OnlineEngine.FEN]) && drapeau(etat, OnlineEngine.A_MON_TOUR))
                    || entier(etat, OnlineEngine.ISSUE) != 0);
            verifie(s != null, "le bot a répondu au coup " + (t + 1));
            if (s == null) break;
            String[] coups = s[OnlineEngine.NOTATIONS].isEmpty() ? new String[0] : s[OnlineEngine.NOTATIONS].split(" ");
            verifie(coups.length >= 2 * joues - 1 && entier(s, OnlineEngine.DERNIER_COUP) >= 0,
                    "coups reconstruits : " + String.join(" ", coups));
            if (entier(s, OnlineEngine.ISSUE) != 0) finie = true;
        }
        verifie(joues >= 1, "au moins un coup a traversé le pont");

        System.out.println("--- Cause de fin : cohérence du camp annoncé ---");
        s = etat();
        int cause = entier(s, OnlineEngine.CAUSE_FIN);
        boolean finie2 = entier(s, OnlineEngine.ISSUE) != 0;
        verifie(cause >= 0 && cause <= 3, "la cause de fin est dans l'intervalle attendu");
        // La partie court encore : aucune cause ne doit être annoncée. L'inverse — annoncer
        // un mat sur une position jouable — serait le défaut le plus visible.
        if (!finie2) verifie(cause == OnlineEngine.FIN_AUCUNE,
                             "aucune cause annoncée tant que la partie court");
        // Et si elle est finie, la cause doit s'accorder avec le vainqueur déclaré par le
        // serveur : c'est exactement ce que le drapeau « à mon tour » ne permettait pas de
        // déduire, puisqu'il retombe à faux pour les deux joueurs.
        if (finie2 && (cause == OnlineEngine.FIN_MAT_BLANCS || cause == OnlineEngine.FIN_MAT_NOIRS)) {
            boolean blancsGagnent = (cause == OnlineEngine.FIN_MAT_BLANCS);
            boolean p1Gagne = entier(s, OnlineEngine.ISSUE) == 1;
            boolean jeSuisBlanc = drapeau(s, OnlineEngine.JE_SUIS_BLANC);
            // player1 EST le camp blanc, côté serveur.
            verifie(blancsGagnent == p1Gagne,
                    "le camp mat annoncé s'accorde avec le vainqueur du serveur");
            System.out.println("       mat : les " + (blancsGagnent ? "Blancs" : "Noirs")
                    + " gagnent ; nous jouions les " + (jeSuisBlanc ? "Blancs" : "Noirs"));
        }

        System.out.println("--- Roi en échec et fin ---");
        s = etat();
        int echec = entier(s, OnlineEngine.CASE_ECHEC);
        verifie(echec == -1 || (echec >= 0 && echec < 64),
                "la case d'échec est soit absente, soit valide (" + echec + ")");

        verifie(e.nativeOnlineLeaveGame(), "on quitte la partie");
        s = attendre(20000, false, (etat) -> entier(etat, OnlineEngine.PHASE) == OnlineEngine.LOBBY);
        verifie(s != null, "retour au lobby");

        System.out.println("--- Déconnexion ---");
        e.nativeOnlineDisconnect();
        verifie(entier(etat(), OnlineEngine.PHASE) == OnlineEngine.DECONNECTE, "session libérée");

        conclure();
    }

    static void conclure() {
        System.out.println("\n" + (echecs == 0 ? "PONT EN LIGNE VALIDE" : "DES TESTS ONT ECHOUE")
                + " (" + echecs + " échec(s))");
        System.exit(echecs == 0 ? 0 : 1);
    }
}
