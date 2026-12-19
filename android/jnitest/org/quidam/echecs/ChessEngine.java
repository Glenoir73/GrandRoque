// SPDX-License-Identifier: GPL-3.0-or-later
package org.quidam.echecs;

// Copie de la declaration Kotlin, en Java, pour valider le pont JNI hors Android.
public final class ChessEngine {
    static { System.loadLibrary("echecs"); }
    public native void nativeInit(int langue);
    public native void nativeNewGame(boolean joueurBlanc);
    public native void nativeSetLevel(int niveau);
    public native String nativeBoard();
    public native boolean nativeIsPlayerTurn();
    public native boolean nativePlayerIsWhite();
    public native int nativeStatus();
    public native String nativeStatusText();
    public native int nativeCheckSquare();
    public native int[] nativeDestinations(int from);
    public native boolean nativeIsPromotion(int from, int to);
    public native boolean nativePlay(int from, int to, int promo);
    public native int nativeEngineMove();
    public native boolean nativeCanUndo();
    public native boolean nativeUndo();
    public native int nativeLastMove();
    public native String[] nativeNotations();
    public native String nativeText(int id);
    public native int nativeEvaluate();
    public native int nativeLastDepth();
    public native long nativeLastNodes();
    public native int nativeLastScore();
    public native void nativeStop();
    public native void nativeCancelAnalyses(int jusqua);
    public native void nativeSetLanguage(int langue);
    public native String nativeFen();
    public native String nativeAnalyse(String fen, int tempsMs, int id, Object ecouteur);
}
