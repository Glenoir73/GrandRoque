// SPDX-License-Identifier: GPL-3.0-or-later
// jni_bridge.cpp — Passerelle entre Kotlin et le code commun de core/.
//
// L'interface est volontairement MINCE : aucune regle du jeu ici, uniquement de la conversion
// de types. Toute la logique vit dans core/game/game.cpp, partagee avec la version Windows.
// Ajouter une regle ici serait la dupliquer, et les deux versions divergeraient.
//
// MODELE DE CONCURRENCE : il n'existe qu'une seule partie (g_jeu) et le moteur d'echecs utilise
// des variables globales (table de transposition, tables d'historique). Deux recherches en
// parallele corrompraient l'etat. Un mutex serialise donc TOUS les appels, et c'est aussi ce
// qui rend sans danger l'appel de nativeEngineMove depuis un thread de travail Kotlin pendant
// que le fil principal lit le plateau pour dessiner.
#include <jni.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "../../../../../core/game/game.h"
#include "../../../../../core/game/langue.h"
#include "../../../../../core/engine/eval.h"

namespace {

std::mutex   g_mutex;
Game*        g_jeu = nullptr;

// Le moteur (table de transposition, tables d'historique) est global et non reentrant : une
// seule RECHERCHE a la fois, quelle qu'elle soit — coup de l'ordinateur, evaluation, analyse.
// Ce second verrou ne protege que cela. L'analyse travaille sur une COPIE de la position et ne
// garde donc pas g_mutex pendant sa minute de calcul : jouer, annuler ou redessiner restent
// possibles, il suffit d'arreter l'analyse avant de lancer une autre recherche.
// Ordre de prise, toujours le meme pour eviter tout interblocage : g_mutex, puis g_recherche.
std::mutex   g_recherche;

// Annulation des analyses. Chaque analyse porte un numero croissant choisi par Kotlin ;
// nativeCancelAnalyses(n) arrete toutes celles de numero <= n, y compris une qui n'aurait pas
// encore commence (elle rendra la main aussitot). Le drapeau de la recherche en cours est
// propre a l'appelant (definirDrapeauArret) : requestStop() seul serait efface si la
// recherche demarrait juste apres la demande.
std::mutex           g_annulMutex;
int                  g_annulJusqua = 0;
int                  g_analyseCourante = 0;
std::atomic<bool>*   g_drapeauCourant = nullptr;
bool                 g_analyseDepuisCoup = false;   // sous g_recherche

// Analyses jamais lancees si leur numero est deja annule
bool analyseAnnulee(int id) {
    std::lock_guard<std::mutex> v(g_annulMutex);
    return id <= g_annulJusqua;
}

// Diagnostics de la DERNIERE recherche. choisirCoupMoteur() les remplit deja ; il suffit de
// les retenir, puisque le coup rendu par nativeEngineMove() ne peut porter qu'un entier.
// Profondeur et noeuds a zero signalent un coup de livre : la recherche n'a pas eu lieu.
int      g_profondeur = 0;
uint64_t g_noeuds = 0;
int      g_scoreCp = 0;

Game& jeu() {
    if (!g_jeu) g_jeu = new Game();
    return *g_jeu;
}

jstring versJava(JNIEnv* env, const std::string& s) {
    return env->NewStringUTF(s.c_str());
}

// Un coup tient dans un entier : case de depart, case d'arrivee, piece de promotion.
// Cela evite de definir une classe Java miroir pour un simple triplet.
constexpr jint CODE_AUCUN = -1;
jint encoderCoup(const Move& m) {
    if (m.from < 0) return CODE_AUCUN;
    int promo = (m.promotion == NO_PIECE) ? 7 : (int)m.promotion;
    return m.from | (m.to << 6) | (promo << 12);
}

PieceType promoDepuisCode(jint code) {
    return (code < 0 || code > 5) ? NO_PIECE : (PieceType)code;
}

} // namespace

extern "C" {

JNIEXPORT void JNICALL
Java_org_quidam_echecs_ChessEngine_nativeInit(JNIEnv*, jobject, jint langue) {
    std::lock_guard<std::mutex> v(g_mutex);
    definirLangue((Langue)langue);
    Game::initEngineOnce();
    jeu();
}

JNIEXPORT void JNICALL
Java_org_quidam_echecs_ChessEngine_nativeNewGame(JNIEnv*, jobject, jboolean joueurBlanc) {
    std::lock_guard<std::mutex> v(g_mutex);
    jeu().nouvellePartie(joueurBlanc ? WHITE : BLACK);
    g_profondeur = 0; g_noeuds = 0; g_scoreCp = 0;
}

JNIEXPORT void JNICALL
Java_org_quidam_echecs_ChessEngine_nativeSetLevel(JNIEnv*, jobject, jint niveau) {
    std::lock_guard<std::mutex> v(g_mutex);
    if (niveau < 0) niveau = 0;
    if (niveau > 3) niveau = 3;
    jeu().setNiveau((Level)niveau);
}

// Plateau en 64 caracteres, index 0 = a1 (convention LERF du moteur).
// Majuscules = Blancs, minuscules = Noirs, point = case vide.
JNIEXPORT jstring JNICALL
Java_org_quidam_echecs_ChessEngine_nativeBoard(JNIEnv* env, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    static const char LETTRES[] = "PNBRQK";
    const Board& b = jeu().board();
    std::string s(64, '.');
    for (int sq = 0; sq < SQ_NB; sq++) {
        PieceType pt = b.pieceOn[sq];
        if (pt == NO_PIECE) continue;
        char c = LETTRES[(int)pt];
        s[sq] = (b.colorOn[sq] == WHITE) ? c : (char)(c - 'A' + 'a');
    }
    return versJava(env, s);
}

JNIEXPORT jboolean JNICALL
Java_org_quidam_echecs_ChessEngine_nativeIsPlayerTurn(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    return jeu().auJoueur() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_org_quidam_echecs_ChessEngine_nativePlayerIsWhite(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    return jeu().couleurJoueur() == WHITE ? JNI_TRUE : JNI_FALSE;
}

// 0 = partie en cours ; toute autre valeur = partie terminee (ordinal de GameState).
JNIEXPORT jint JNICALL
Java_org_quidam_echecs_ChessEngine_nativeStatus(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    return (jint)jeu().etat();
}

JNIEXPORT jstring JNICALL
Java_org_quidam_echecs_ChessEngine_nativeStatusText(JNIEnv* env, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    return versJava(env, libelleEtat(jeu().etat()));
}

// Case du roi en echec, ou -1. Sert a la surligner.
JNIEXPORT jint JNICALL
Java_org_quidam_echecs_ChessEngine_nativeCheckSquare(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    return jeu().caseEchec();
}

// Cases d'arrivee possibles depuis 'from'. Les quatre promotions partagent une meme case
// d'arrivee : elle n'apparait qu'une fois.
JNIEXPORT jintArray JNICALL
Java_org_quidam_echecs_ChessEngine_nativeDestinations(JNIEnv* env, jobject, jint from) {
    std::vector<jint> cases;
    {
        std::lock_guard<std::mutex> v(g_mutex);
        for (const Move& m : jeu().coupsDepuis(from)) {
            bool deja = false;
            for (jint c : cases) if (c == m.to) deja = true;
            if (!deja) cases.push_back(m.to);
        }
    }
    jintArray r = env->NewIntArray((jsize)cases.size());
    if (!cases.empty()) env->SetIntArrayRegion(r, 0, (jsize)cases.size(), cases.data());
    return r;
}

JNIEXPORT jboolean JNICALL
Java_org_quidam_echecs_ChessEngine_nativeIsPromotion(JNIEnv*, jobject, jint from, jint to) {
    std::lock_guard<std::mutex> v(g_mutex);
    return jeu().estPromotion(from, to) ? JNI_TRUE : JNI_FALSE;
}

// Joue un coup du joueur. promo vaut -1 hors promotion, sinon l'ordinal de PieceType.
JNIEXPORT jboolean JNICALL
Java_org_quidam_echecs_ChessEngine_nativePlay(JNIEnv*, jobject, jint from, jint to, jint promo) {
    std::lock_guard<std::mutex> v(g_mutex);
    Move m;
    if (!jeu().trouverCoup(from, to, promoDepuisCode(promo), m)) return JNI_FALSE;
    jeu().jouer(m);
    return JNI_TRUE;
}

// Cherche ET joue le coup du moteur, puis retourne le coup pour que l'interface le surligne.
// BLOQUANT : jusqu'a plusieurs secondes au niveau Avance. A n'appeler que depuis un thread de
// travail — Kotlin s'en charge via Dispatchers.Default.
JNIEXPORT jint JNICALL
Java_org_quidam_echecs_ChessEngine_nativeEngineMove(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    Game& g = jeu();
    if (estTermine(g.etat()) || g.auJoueur()) return CODE_AUCUN;

    int profondeur = 0, score = 0;
    uint64_t noeuds = 0;
    std::lock_guard<std::mutex> rech(g_recherche);
    // Les niveaux faibles ne doivent pas profiter des entrees profondes laissees par
    // l'analyse continue : on repart d'une table vide (comme sous Windows et Linux).
    if (g_analyseDepuisCoup) { initTranspositionTable(64); g_analyseDepuisCoup = false; }
    Move coup = choisirCoupMoteur(g.board(), g.hashHistory(), g.niveau(),
                                  &profondeur, &noeuds, &score);
    Move legal;
    if (!g.trouverCoup(coup.from, coup.to, coup.promotion, legal)) return CODE_AUCUN;
    g_profondeur = profondeur; g_noeuds = noeuds; g_scoreCp = score;
    g.jouer(legal);
    return encoderCoup(legal);
}

// Demande l'arret de la recherche en cours.
//
// SEULE FONCTION DU PONT A NE PAS PRENDRE LE MUTEX, et c'est volontaire : la recherche le
// detient pendant toute sa duree. L'attendre ici reviendrait a ne pouvoir l'arreter qu'une
// fois terminee. requestStop() ne touche qu'un drapeau atomique, relu par la recherche a
// intervalles rapproches ; l'appeler depuis un autre thread est son usage prevu.
JNIEXPORT void JNICALL
Java_org_quidam_echecs_ChessEngine_nativeStop(JNIEnv*, jobject) {
    requestStop();
}

// Arrete toutes les analyses de numero <= jusqua (en cours ou a venir). Ne prend ni g_mutex
// ni g_recherche : rend la main immediatement, comme nativeStop.
JNIEXPORT void JNICALL
Java_org_quidam_echecs_ChessEngine_nativeCancelAnalyses(JNIEnv*, jobject, jint jusqua) {
    std::lock_guard<std::mutex> v(g_annulMutex);
    if (jusqua > g_annulJusqua) g_annulJusqua = jusqua;
    if (g_drapeauCourant && g_analyseCourante <= g_annulJusqua) g_drapeauCourant->store(true);
}

// Langue de la notation (lettres des pieces) : suit le reglage de l'application.
JNIEXPORT void JNICALL
Java_org_quidam_echecs_ChessEngine_nativeSetLanguage(JNIEnv*, jobject, jint langue) {
    std::lock_guard<std::mutex> v(g_mutex);
    definirLangue((Langue)langue);
}

// Position courante de la partie solo, en FEN.
JNIEXPORT jstring JNICALL
Java_org_quidam_echecs_ChessEngine_nativeFen(JNIEnv* env, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    return versJava(env, jeu().board().toFEN());
}

// Analyse a pleine force, comme sous Windows et Linux (evaluation et meilleur coup).
//
//   fen      : position a analyser ; vide = position courante de la partie solo, avec son
//              historique (repetitions). Le jeu en ligne passe la FEN du serveur.
//   tempsMs  : budget ; l'analyse s'arrete plus tot si elle est annulee.
//   id       : numero de l'analyse (voir nativeCancelAnalyses).
//   ecouteur : objet Kotlin dont la methode
//                onInfo(profondeur, scoreCp, mat, coup, notation, noeuds, tempsMs)
//              est appelee a chaque profondeur terminee, DEPUIS CE FIL (celui de l'appelant).
//
// Scores du point de vue du camp AU TRAIT ; mat = N > 0 s'il mate en N, < 0 s'il est mate.
// Rend « coup;score;mat;profondeur;noeuds;legaux;notation », ou une chaine vide si l'analyse
// a ete annulee avant d'avoir pu commencer ou si la position est invalide.
JNIEXPORT jstring JNICALL
Java_org_quidam_echecs_ChessEngine_nativeAnalyse(JNIEnv* env, jobject, jstring jfen, jint tempsMs,
                                                 jint id, jobject ecouteur) {
    if (analyseAnnulee(id)) return versJava(env, std::string());

    // 1. Copier la position sous g_mutex, puis le relacher : la partie reste utilisable.
    Board b;
    std::vector<uint64_t> hashes;
    {
        const char* c = jfen ? env->GetStringUTFChars(jfen, nullptr) : nullptr;
        std::string fen = c ? c : "";
        if (c) env->ReleaseStringUTFChars(jfen, c);
        std::lock_guard<std::mutex> v(g_mutex);
        if (fen.empty()) {
            b = jeu().board();
            hashes = jeu().hashHistory();
        } else {
            if (!b.loadFEN(fen)) return versJava(env, std::string());
            hashes.push_back(b.hashKey);
        }
    }
    std::vector<Move> legaux;
    generateLegalMoves(b, legaux);
    Board pourNotation = b;   // la recherche modifie b pendant qu'elle tourne : on note sur une copie

    jmethodID onInfo = nullptr;
    if (ecouteur) {
        jclass cls = env->GetObjectClass(ecouteur);
        onInfo = env->GetMethodID(cls, "onInfo", "(IIIILjava/lang/String;JI)V");
        env->DeleteLocalRef(cls);
        if (!onInfo) { env->ExceptionClear(); }
    }

    // 2. Une seule recherche a la fois (le coup de l'ordinateur attend la fin de celle-ci).
    std::lock_guard<std::mutex> rech(g_recherche);
    std::atomic<bool> stop{false};
    {
        std::lock_guard<std::mutex> v(g_annulMutex);
        if (id <= g_annulJusqua) return versJava(env, std::string());
        g_analyseCourante = id;
        g_drapeauCourant = &stop;
    }
    definirDrapeauArret(&stop);
    g_analyseDepuisCoup = true;

    auto notation = [&](const Move& m) -> std::string {
        for (const Move& l : legaux)
            if (l.from == m.from && l.to == m.to && l.promotion == m.promotion)
                return notationCoup(pourNotation, legaux, l);
        return std::string();
    };

    int score = 0, profondeur = 0;
    uint64_t noeuds = 0;
    Move meilleur;
    if (!legaux.empty()) {
        RapporteurRecherche rapporteur = [&](const InfoRecherche& i) {
            if (!onInfo) return;
            jstring jn = versJava(env, notation(i.meilleurCoup));
            env->CallVoidMethod(ecouteur, onInfo, (jint)i.profondeur, (jint)i.scoreCp,
                                (jint)(i.estMat ? i.matEnCoups : 0), encoderCoup(i.meilleurCoup),
                                jn, (jlong)i.noeuds, (jint)i.tempsMs);
            env->DeleteLocalRef(jn);
            if (env->ExceptionCheck()) env->ExceptionClear();
        };
        SearchResult r = searchBestMove(b, 64, tempsMs > 0 ? tempsMs : 1000, hashes, rapporteur);
        meilleur = r.bestMove; score = r.score; profondeur = r.depthReached; noeuds = r.nodes;
        if (meilleur.from < 0) meilleur = legaux[0];
    } else {
        score = b.inCheck(b.sideToMove) ? -MATE_SCORE : 0;
    }

    definirDrapeauArret(nullptr);
    {
        std::lock_guard<std::mutex> v(g_annulMutex);
        g_drapeauCourant = nullptr;
    }
    int mat = 0;
    if (score > MATE_SCORE - 1000) mat = (MATE_SCORE - score + 1) / 2;
    else if (score < -MATE_SCORE + 1000 && !legaux.empty()) mat = -((MATE_SCORE + score + 1) / 2);

    std::string out = std::to_string(legaux.empty() ? -1 : encoderCoup(meilleur)) + ";" +
                      std::to_string(score) + ";" + std::to_string(mat) + ";" +
                      std::to_string(profondeur) + ";" + std::to_string(noeuds) + ";" +
                      std::to_string(legaux.size()) + ";" +
                      (legaux.empty() ? std::string() : notation(meilleur));
    return versJava(env, out);
}

JNIEXPORT jboolean JNICALL
Java_org_quidam_echecs_ChessEngine_nativeCanUndo(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    return jeu().peutAnnuler() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_org_quidam_echecs_ChessEngine_nativeUndo(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    return jeu().annulerCoupJoueur() ? JNI_TRUE : JNI_FALSE;
}

// Dernier coup joue, pour le surlignage apres une annulation ou au demarrage.
JNIEXPORT jint JNICALL
Java_org_quidam_echecs_ChessEngine_nativeLastMove(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    const auto& h = jeu().historique();
    return h.empty() ? CODE_AUCUN : encoderCoup(h.back().move);
}

// Notation de tous les demi-coups, dans l'ordre.
JNIEXPORT jobjectArray JNICALL
Java_org_quidam_echecs_ChessEngine_nativeNotations(JNIEnv* env, jobject) {
    std::vector<std::string> notations;
    {
        std::lock_guard<std::mutex> v(g_mutex);
        for (const PlayedMove& pm : jeu().historique()) notations.push_back(pm.notation);
    }
    jclass classeString = env->FindClass("java/lang/String");
    jobjectArray r = env->NewObjectArray((jsize)notations.size(), classeString, nullptr);
    for (jsize i = 0; i < (jsize)notations.size(); i++) {
        jstring s = versJava(env, notations[i]);
        env->SetObjectArrayElement(r, i, s);
        env->DeleteLocalRef(s);   // sans cela, la table des references locales deborde
    }
    return r;
}

// Textes de l'interface : ils viennent de core/game/langue.cpp, PAS des ressources Android.
// Une seule table pour les trois plateformes, donc aucune traduction a maintenir en double.
JNIEXPORT jstring JNICALL
Java_org_quidam_echecs_ChessEngine_nativeText(JNIEnv* env, jobject, jint id) {
    std::lock_guard<std::mutex> v(g_mutex);
    return versJava(env, std::string(T((Txt)id)));
}

// Evaluation de la position courante, en centipions du point de vue des Blancs.
// Cout : environ 200 ms. A appeler depuis un thread de travail, comme la recherche.
JNIEXPORT jint JNICALL
Java_org_quidam_echecs_ChessEngine_nativeEvaluate(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    std::lock_guard<std::mutex> rech(g_recherche);
    return evaluerPosition(jeu().board(), jeu().hashHistory());
}

// ===== Diagnostics de la derniere recherche =====
//
// Trois lectures plutot qu'une structure : un entier traverse JNI sans allocation ni classe
// miroir cote Java, et ces valeurs ne sont lues qu'une fois par coup.
// Profondeur ET noeuds a zero = coup de livre, l'interface l'affiche ainsi.

JNIEXPORT jint JNICALL
Java_org_quidam_echecs_ChessEngine_nativeLastDepth(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    return (jint)g_profondeur;
}

// jlong et non jint : au niveau Avance la recherche depasse largement le milliard de noeuds
// sur une partie longue, et un entier 32 bits deborderait.
JNIEXPORT jlong JNICALL
Java_org_quidam_echecs_ChessEngine_nativeLastNodes(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    return (jlong)g_noeuds;
}

// Score de la recherche, en centipions DU POINT DE VUE DU MOTEUR (positif = il est mieux).
// A ne pas confondre avec nativeEvaluate(), qui rend le point de vue des Blancs.
JNIEXPORT jint JNICALL
Java_org_quidam_echecs_ChessEngine_nativeLastScore(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    return (jint)g_scoreCp;
}

} // extern "C"
