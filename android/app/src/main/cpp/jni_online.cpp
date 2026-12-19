// SPDX-License-Identifier: GPL-3.0-or-later
// jni_online.cpp — Le client de jeu en ligne, exposé à Kotlin.
//
// Le protocole lui-meme n'est PAS ici : il vit dans core/net/online.cpp, le meme fichier que
// compile la version Windows et que fait tourner le bot. Ce pont ne fait que deux choses —
// traduire les types, et fournir au client un transport HTTP.
//
// POURQUOI LE TRANSPORT EST EN KOTLIN ET NON ICI
// online::Transport est volontairement abstrait, et chaque plateforme l'implemente avec ce
// qu'elle a : WinHTTP sous Windows, des sockets pour le bot. Sous Android, l'ecrire en C++
// obligerait a embarquer de quoi faire du TLS, que le NDK ne fournit pas. On appelle donc
// Kotlin par JNI, et la plateforme s'occupe du chiffrement, des proxys et de la permission
// reseau. Le code commun, lui, ignore toujours ou il tourne.
//
// DEUX MUTEX DISTINCTS, ET C'EST DELIBERE
// jni_bridge.cpp serialise ses appels derriere g_mutex, que la recherche detient jusqu'a cinq
// secondes. Partager ce verrou ferait attendre un sondage reseau derriere une evaluation, et
// la partie en ligne paraitrait figee. Le client en ligne a donc le sien. Les deux ne se
// croisent jamais : aucune fonction d'ici ne touche a la partie locale.
#include <jni.h>

#include <mutex>
#include <string>
#include <vector>

#include "../../../../../core/game/game.h"
#include "../../../../../core/net/online.h"

namespace {

JavaVM*   g_vm = nullptr;
jclass    g_classeTransport = nullptr;   // reference GLOBALE : voir nativeOnlineStart
jmethodID g_methodePoster = nullptr;

// ===== Transport : appel retour vers Kotlin =====

class TransportJni : public online::Transport {
public:
    online::Reponse poster(const std::string& url, const std::string& parametres) override;
};

online::Reponse TransportJni::poster(const std::string& url, const std::string& parametres) {
    online::Reponse r;
    if (!g_vm || !g_classeTransport || !g_methodePoster) {
        r.erreur = "transport non initialise";
        return r;
    }

    // Le fil appelant vient de Kotlin dans l'usage normal, donc deja rattache a la JVM. Le
    // rattachement n'est la que pour le cas ou un fil natif appellerait : sans JNIEnv, tout
    // appel JNI planterait le processus au lieu de rendre une erreur.
    JNIEnv* env = nullptr;
    bool rattache = false;
    if (g_vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) {
        // AttachCurrentThread n'a pas la meme signature partout : le JNI d'Android attend un
        // JNIEnv**, celui des JDK de bureau un void**. Sans cette distinction, le fichier ne
        // compile que d'un cote — et le banc d'essai hors Android ne servirait plus a rien.
#ifdef __ANDROID__
        if (g_vm->AttachCurrentThread(&env, nullptr) != JNI_OK) {
#else
        if (g_vm->AttachCurrentThread(reinterpret_cast<void**>(&env), nullptr) != JNI_OK) {
#endif
            r.erreur = "fil non rattachable a la JVM";
            return r;
        }
        rattache = true;
    }

    jstring jUrl = env->NewStringUTF(url.c_str());
    jstring jParams = env->NewStringUTF(parametres.c_str());
    jstring jCorps = static_cast<jstring>(
        env->CallStaticObjectMethod(g_classeTransport, g_methodePoster, jUrl, jParams));
    env->DeleteLocalRef(jUrl);
    env->DeleteLocalRef(jParams);

    // Une exception Java qui remonterait dans du C++ laisserait la JVM dans un etat invalide
    // au prochain appel JNI : il faut la consommer ici et la traduire en erreur de transport.
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        r.erreur = "erreur reseau";
    } else if (jCorps) {
        const char* octets = env->GetStringUTFChars(jCorps, nullptr);
        if (octets) {
            r.corps = octets;
            env->ReleaseStringUTFChars(jCorps, octets);
            r.ok = true;
            r.codeHttp = 200;
        } else {
            r.erreur = "reponse illisible";
        }
        env->DeleteLocalRef(jCorps);
    } else {
        // Kotlin rend null quand la requete a echoue : pas de reseau, delai depasse, refus.
        r.erreur = "connexion impossible";
    }

    if (rattache) g_vm->DetachCurrentThread();
    return r;
}

// ===== Etat =====

std::mutex       g_mutex;                // distinct de celui de jni_bridge.cpp, voir en-tete
TransportJni     g_transport;
online::Client*  g_client = nullptr;

// Position courante, reconstruite depuis la FEN du serveur. Elle ne sert qu'a l'affichage :
// surligner les destinations possibles et reconnaitre une promotion. Le serveur reste
// l'arbitre, c'est lui qui valide ou refuse chaque coup.
Board            g_plateau{};
std::string      g_fenChargee;
std::vector<Move> g_legaux;

// Coups de la partie, reconstruits localement : le serveur ne transmet que la position. Le
// coup joue est retrouve parmi les coups legaux (deduireCoups, comme sous Windows et Linux),
// ce qui donne la notation et le dernier coup a surligner.
std::vector<std::string> g_notations;
int              g_dernierCoup = -1;
int              g_idPartieSuivie = 0;

int encoderCoup(const Move& m) {
    if (m.from < 0) return -1;
    int promo = (m.promotion == NO_PIECE) ? 7 : (int)m.promotion;
    return m.from | (m.to << 6) | (promo << 12);
}

void majPlateau() {
    if (!g_client) return;
    if (g_client->idPartie() != g_idPartieSuivie) {
        g_idPartieSuivie = g_client->idPartie();
        g_notations.clear();
        g_dernierCoup = -1;
        g_fenChargee.clear();
    }
    const std::string& fen = g_client->partie().fen;
    if (fen.empty() || fen == g_fenChargee) return;

    std::vector<Move> coups;
    const bool suite = !g_fenChargee.empty() && deduireCoups(g_plateau, fen, coups) && !coups.empty();
    Board nouveau;
    if (!nouveau.loadFEN(fen)) return;
    if (suite) {
        Board travail = g_plateau;
        for (const Move& m : coups) {
            std::vector<Move> legaux;
            generateLegalMoves(travail, legaux);
            g_notations.push_back(notationCoup(travail, legaux, m));
            Undo u;
            travail.makeMove(m, u);
        }
        g_dernierCoup = encoderCoup(coups.back());
    } else {
        // Position sans lien avec la precedente (debut de partie, ou sondage manque) :
        // on renonce a l'historique plutot que d'inventer des coups.
        g_notations.clear();
        g_dernierCoup = -1;
    }
    g_plateau = nouveau;
    g_fenChargee = fen;
    g_legaux.clear();
    generateLegalMoves(g_plateau, g_legaux);
}

std::string plateau64() {
    static const char LETTRES[] = "PNBRQK";
    if (g_fenChargee.empty()) return std::string();
    std::string s(64, '.');
    for (int sq = 0; sq < SQ_NB; sq++) {
        PieceType pt = g_plateau.pieceOn[sq];
        if (pt == NO_PIECE) continue;
        char c = LETTRES[(int)pt];
        s[sq] = (g_plateau.colorOn[sq] == WHITE) ? c : (char)(c - 'A' + 'a');
    }
    return s;
}

jstring versJava(JNIEnv* env, const std::string& s) { return env->NewStringUTF(s.c_str()); }

} // namespace

extern "C" {

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    g_vm = vm;
    return JNI_VERSION_1_6;
}

// Cree le client pour l'adresse donnee, et memorise de quoi rappeler Kotlin.
//
// FindClass est fait ICI, depuis un fil Java, et le resultat conserve en reference globale :
// appele plus tard depuis un fil natif, FindClass echouerait, faute de chargeur de classes
// associe au fil.
JNIEXPORT void JNICALL
Java_org_quidam_echecs_OnlineEngine_nativeOnlineStart(JNIEnv* env, jobject, jstring url) {
    std::lock_guard<std::mutex> v(g_mutex);

    // Les tables d'attaque et les bitboards magiques sont indispensables : majPlateau()
    // genere les coups legaux de la position recue, ce qui les suppose construits. L'appel
    // est idempotent, et le faire ICI rend le pont en ligne autonome — sans lui, il ne
    // fonctionnerait que si le pont solo avait ete touche avant, et plantait sinon dans
    // bishopAttacks sur une table vide.
    Game::initEngineOnce();

    if (!g_classeTransport) {
        jclass locale = env->FindClass("org/quidam/echecs/OnlineTransport");
        if (locale) {
            g_classeTransport = static_cast<jclass>(env->NewGlobalRef(locale));
            env->DeleteLocalRef(locale);
            g_methodePoster = env->GetStaticMethodID(
                g_classeTransport, "poster",
                "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;");
        }
    }

    const char* octets = env->GetStringUTFChars(url, nullptr);
    std::string adresse = octets ? octets : "";
    if (octets) env->ReleaseStringUTFChars(url, octets);

    delete g_client;
    g_client = new online::Client(g_transport, adresse);
    g_fenChargee.clear();
    g_legaux.clear();
}

JNIEXPORT jboolean JNICALL
Java_org_quidam_echecs_OnlineEngine_nativeOnlineConnect(JNIEnv* env, jobject, jstring pseudo) {
    std::lock_guard<std::mutex> v(g_mutex);
    if (!g_client) return JNI_FALSE;
    const char* octets = env->GetStringUTFChars(pseudo, nullptr);
    std::string nom = octets ? octets : "";
    if (octets) env->ReleaseStringUTFChars(pseudo, octets);
    return g_client->seConnecter(nom) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_org_quidam_echecs_OnlineEngine_nativeOnlinePoll(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    if (!g_client) return JNI_FALSE;
    bool ok = g_client->sonder();
    majPlateau();
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_org_quidam_echecs_OnlineEngine_nativeOnlineRefreshGame(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    if (!g_client) return JNI_FALSE;
    bool ok = g_client->rafraichirPartie();
    majPlateau();
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_org_quidam_echecs_OnlineEngine_nativeOnlineChallenge(JNIEnv* env, jobject, jstring token) {
    std::lock_guard<std::mutex> v(g_mutex);
    if (!g_client) return JNI_FALSE;
    const char* octets = env->GetStringUTFChars(token, nullptr);
    std::string cible = octets ? octets : "";
    if (octets) env->ReleaseStringUTFChars(token, octets);
    return g_client->defier(cible) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_org_quidam_echecs_OnlineEngine_nativeOnlineCancelChallenge(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    return (g_client && g_client->annulerDefi()) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_org_quidam_echecs_OnlineEngine_nativeOnlineRespond(JNIEnv*, jobject, jint id, jboolean oui) {
    std::lock_guard<std::mutex> v(g_mutex);
    return (g_client && g_client->repondreAuDefi(id, oui == JNI_TRUE)) ? JNI_TRUE : JNI_FALSE;
}

// Cases d'arrivee legales depuis 'from', dans la position transmise par le serveur.
JNIEXPORT jintArray JNICALL
Java_org_quidam_echecs_OnlineEngine_nativeOnlineDestinations(JNIEnv* env, jobject, jint from) {
    std::vector<jint> cases;
    {
        std::lock_guard<std::mutex> v(g_mutex);
        for (const Move& m : g_legaux) {
            if (m.from != from) continue;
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
Java_org_quidam_echecs_OnlineEngine_nativeOnlineIsPromotion(JNIEnv*, jobject, jint de, jint vers) {
    std::lock_guard<std::mutex> v(g_mutex);
    for (const Move& m : g_legaux)
        if (m.from == de && m.to == vers && m.promotion != NO_PIECE) return JNI_TRUE;
    return JNI_FALSE;
}

// Propose un coup au serveur. Le Move complet est reconstruit ICI, a partir des coups legaux
// de la position : Kotlin n'a ainsi aucune regle du jeu a connaitre, pas meme pour distinguer
// un roque d'un deplacement de roi ordinaire.
JNIEXPORT jboolean JNICALL
Java_org_quidam_echecs_OnlineEngine_nativeOnlinePlay(JNIEnv*, jobject,
                                                     jint de, jint vers, jint promo) {
    std::lock_guard<std::mutex> v(g_mutex);
    if (!g_client) return JNI_FALSE;
    PieceType voulue = (promo < 0 || promo > 5) ? NO_PIECE : (PieceType)promo;
    for (const Move& m : g_legaux) {
        if (m.from != de || m.to != vers) continue;
        if (m.promotion != NO_PIECE && m.promotion != voulue) continue;
        return g_client->jouerCoup(m) ? JNI_TRUE : JNI_FALSE;
    }
    return JNI_FALSE;
}

// Position telle qu'elle SERAIT apres ce coup, sans rien envoyer ni modifier.
//
// Sert a l'affichage immediat. Sur un telephone, attendre l'aller-retour reseau avant de voir
// sa propre piece bouger donne une impression de blocage : on finit par voir son coup
// apparaitre en meme temps que la reponse de l'adversaire. Le damier montre donc tout de
// suite ce resultat, que l'etat du serveur remplacera des qu'il arrive — et corrigera, dans
// le cas improbable ou le coup serait refuse.
//
// Le coup est applique puis DEFAIT : g_plateau reste la position du serveur, qui demeure la
// seule verite. Rend une chaine vide si le coup n'est pas legal.
JNIEXPORT jstring JNICALL
Java_org_quidam_echecs_OnlineEngine_nativeOnlinePreview(JNIEnv* env, jobject,
                                                        jint de, jint vers, jint promo) {
    std::lock_guard<std::mutex> v(g_mutex);
    PieceType voulue = (promo < 0 || promo > 5) ? NO_PIECE : (PieceType)promo;
    for (const Move& m : g_legaux) {
        if (m.from != de || m.to != vers) continue;
        if (m.promotion != NO_PIECE && m.promotion != voulue) continue;
        Undo u;
        g_plateau.makeMove(m, u);
        std::string apres = plateau64();
        g_plateau.unmakeMove(m, u);
        return versJava(env, apres);
    }
    return versJava(env, std::string());
}

JNIEXPORT jboolean JNICALL
Java_org_quidam_echecs_OnlineEngine_nativeOnlineClaimDraw(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    return (g_client && g_client->reclamerNulle()) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_org_quidam_echecs_OnlineEngine_nativeOnlineLeaveGame(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    if (!g_client) return JNI_FALSE;
    bool ok = g_client->quitterLaPartie();
    g_fenChargee.clear();
    g_legaux.clear();
    g_notations.clear();
    g_dernierCoup = -1;
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_org_quidam_echecs_OnlineEngine_nativeOnlineDisconnect(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> v(g_mutex);
    if (!g_client) return;
    g_client->seDeconnecter();
    g_fenChargee.clear();
    g_legaux.clear();
    g_notations.clear();
    g_dernierCoup = -1;
}

// Instantane complet de l'etat, en UN seul appel et sous UN seul verrou.
//
// Dix-huit champs fixes, puis la liste des joueurs par paires (jeton, pseudonyme). Un tableau
// plutot que quinze accesseurs : l'etat change entre deux appels, et quinze lectures
// successives donneraient une image incoherente — c'est la meme discipline d'instantane que
// la version Windows applique a InstantaneReseau.
//
// Les positions sont decrites dans OnlineEngine.kt, qui les relit. Les deux doivent rester
// d'accord : toute insertion ici se fait A LA FIN des champs fixes, jamais au milieu.
JNIEXPORT jobjectArray JNICALL
Java_org_quidam_echecs_OnlineEngine_nativeOnlineSnapshot(JNIEnv* env, jobject) {
    std::vector<std::string> champs;
    {
        std::lock_guard<std::mutex> v(g_mutex);
        if (!g_client) {
            champs = std::vector<std::string>(18, std::string());
            champs[16] = "-1";
            champs[0] = "0";       // Phase::Deconnecte
        } else {
            const online::EtatPartie& p = g_client->partie();
            champs.push_back(std::to_string((int)g_client->phase()));
            champs.push_back(g_client->pseudo());
            champs.push_back(g_client->derniereErreur());
            champs.push_back(std::to_string(g_client->idPartie()));
            champs.push_back(p.valide ? "1" : "0");
            champs.push_back(p.jeSuisBlanc ? "1" : "0");
            champs.push_back(p.aMonTour ? "1" : "0");
            champs.push_back(p.nulleReclamable ? "1" : "0");
            champs.push_back(p.pseudoAdversaire);
            champs.push_back(p.fen);
            champs.push_back(std::to_string((int)p.issue));
            const std::vector<online::DefiRecu>& defis = g_client->defis();
            champs.push_back(defis.empty() ? "0" : std::to_string(defis.front().id));
            champs.push_back(defis.empty() ? std::string() : defis.front().depuisPseudo);
            champs.push_back(plateau64());
            // Roi en echec, pour le surligner comme en solo.
            int echec = -1;
            if (!g_fenChargee.empty() && g_plateau.inCheck(g_plateau.sideToMove))
                echec = bitScanForward(g_plateau.pieces[g_plateau.sideToMove][KING]);
            champs.push_back(std::to_string(echec));

            // Cause de la fin, deduite de la POSITION : le serveur ne transmet que le
            // vainqueur, jamais le « comment ». Voir causeDeFin() dans core/game/game.h,
            // qui porte la regle et l'explication ; l'ordre de l'enumeration est celui que
            // relit CauseFin cote Kotlin.
            int cause = g_fenChargee.empty() ? 0
                                             : (int)causeDeFin(g_plateau, g_legaux);
            champs.push_back(std::to_string(cause));

            // Champs 16 et 17 : dernier coup (code du pont) et notation des coups, separes
            // par des espaces (une notation n'en contient jamais).
            champs.push_back(std::to_string(g_dernierCoup));
            std::string liste;
            for (const std::string& n : g_notations) { if (!liste.empty()) liste += ' '; liste += n; }
            champs.push_back(liste);

            for (const online::JoueurEnLigne& j : g_client->joueurs()) {
                champs.push_back(j.token);
                champs.push_back(j.pseudo);
            }
        }
    }

    jclass classeString = env->FindClass("java/lang/String");
    jobjectArray r = env->NewObjectArray((jsize)champs.size(), classeString, nullptr);
    for (jsize i = 0; i < (jsize)champs.size(); i++) {
        jstring s = versJava(env, champs[i]);
        env->SetObjectArrayElement(r, i, s);
        env->DeleteLocalRef(s);     // sans cela, la table des references locales deborde
    }
    return r;
}

} // extern "C"
