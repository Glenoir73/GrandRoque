// SPDX-License-Identifier: GPL-3.0-or-later
package org.quidam.echecs;

// Copie de la declaration Kotlin, en Java, pour valider le pont du jeu en ligne hors Android.
// Les signatures doivent correspondre exactement a celles de OnlineEngine.kt : jni_online.cpp
// resout les symboles par leur nom complet, paquet compris.
public final class OnlineEngine {
    static { System.loadLibrary("echecs"); }

    public native void nativeOnlineStart(String url);
    public native boolean nativeOnlineConnect(String pseudo);
    public native boolean nativeOnlinePoll();
    public native boolean nativeOnlineRefreshGame();
    public native boolean nativeOnlineChallenge(String token);
    public native boolean nativeOnlineCancelChallenge();
    public native boolean nativeOnlineRespond(int id, boolean accepter);
    public native int[] nativeOnlineDestinations(int from);
    public native boolean nativeOnlineIsPromotion(int de, int vers);
    public native boolean nativeOnlinePlay(int de, int vers, int promo);
    public native String nativeOnlinePreview(int de, int vers, int promo);
    public native boolean nativeOnlineClaimDraw();
    public native boolean nativeOnlineLeaveGame();
    public native void nativeOnlineDisconnect();
    public native String[] nativeOnlineSnapshot();

    // Positions dans l'instantane. Doivent rester d'accord avec jni_online.cpp ET avec
    // OnlineEngine.kt : tout nouveau champ s'ajoute A LA FIN des champs fixes.
    public static final int PHASE = 0, PSEUDO = 1, MESSAGE = 2, ID_PARTIE = 3,
            PARTIE_VALIDE = 4, JE_SUIS_BLANC = 5, A_MON_TOUR = 6, NULLE_RECLAMABLE = 7,
            ADVERSAIRE = 8, FEN = 9, ISSUE = 10, ID_DEFI = 11, DEFI_DE = 12,
            PLATEAU = 13, CASE_ECHEC = 14, CAUSE_FIN = 15, DERNIER_COUP = 16, NOTATIONS = 17, NB_CHAMPS = 18;

    // Doit suivre enum class Phase de core/net/online.h.
    // Doit suivre jni_online.cpp : 1 et 2 nomment le VAINQUEUR, pas le camp mat.
    public static final int FIN_AUCUNE = 0, FIN_MAT_BLANCS = 1, FIN_MAT_NOIRS = 2, FIN_PAT = 3;

    public static final int DECONNECTE = 0, LOBBY = 1, DEFI_ENVOYE = 2,
            EN_PARTIE = 3, PARTIE_FINIE = 4;
}
