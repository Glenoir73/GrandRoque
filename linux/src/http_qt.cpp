// SPDX-License-Identifier: GPL-3.0-or-later
#include "http_qt.h"
#include "../../core/net/http_reponse.h"

#include "../../core/net/json.h"

#include <QSslSocket>
#include <QTcpSocket>
#include <QUrl>
#include <QtGlobal>
#include <cstdio>
#include <cstdlib>
#include <memory>

namespace {

// Trace activee par ECHECS_TRACE=1 dans l'environnement. Elle sort sur stderr, pas sur
// l'interface : une partie en ligne qui se comporte mal se diagnostique en relisant la suite
// des requetes, des codes HTTP et du debut des reponses. Sans la variable, aucun cout.
bool traceActive() {
    static const bool actif = [] {
        const char* v = std::getenv("ECHECS_TRACE");
        return v && *v && *v != '0';
    }();
    return actif;
}

// Extrait la valeur de « action=... » des parametres, qui suffit a identifier la requete.
void tracerEchec(const char* action, const online::Reponse& r) {
    if (traceActive())
        std::fprintf(stderr, "[trace] %-18s ECHEC  %s\n", action, r.erreur.c_str());
}

QByteArray actionDe(const QByteArray& parametres) {
    const int d = parametres.indexOf("action=");
    if (d < 0) return QByteArrayLiteral("?");
    const int f = parametres.indexOf('&', d);
    return parametres.mid(d + 7, (f < 0 ? parametres.size() : f) - d - 7);
}

// Lit la reponse jusqu'a la fin des en-tetes, puis le corps, en respectant Content-Length ou
// un encodage par blocs. Rend false si la lecture echoue ou si le delai expire.
// Lit la reponse en accumulant les octets, puis delegue l'interpretation a
// core/net/http_reponse.h — la MEME que celle du bot. Ce fichier ne sait plus que lire des
// octets sur une socket Qt ; ce qu'ils veulent dire est decide ailleurs, et teste ailleurs.
bool lireReponse(QAbstractSocket& s, int delaiMs, int& codeHttp, QByteArray& corps,
                 QString& erreur, QByteArray* entetesTracees = nullptr) {
    QByteArray brut;
    http::EnTetes entetes;
    bool entetesLues = false;

    for (;;) {
        const bool lu = s.waitForReadyRead(delaiMs);
        if (lu) brut += s.readAll();
        const bool flotFerme = !lu || s.state() != QAbstractSocket::ConnectedState;

        if (!entetesLues) {
            entetesLues = http::analyserEnTetes(std::string(brut.constData(), (size_t)brut.size()),
                                                entetes);
            if (entetesLues && entetesTracees)
                *entetesTracees = brut.left((int)entetes.debutCorps - 4);
            if (!entetesLues) {
                if (brut.size() > (1 << 20)) { erreur = QStringLiteral("en-tetes demesures"); return false; }
                if (flotFerme) { erreur = QStringLiteral("delai depasse avant les en-tetes"); return false; }
                continue;
            }
            codeHttp = entetes.codeHttp;
            // Une redirection n'est pas suivie : api.php n'en emet pas, et en rencontrer une
            // signale qu'on s'adresse au mauvais vhost. Le dire vaut mieux qu'une reponse
            // vide inexplicable.
            if (codeHttp >= 300 && codeHttp < 400) {
                erreur = QStringLiteral("le serveur redirige (%1)").arg(codeHttp);
                return false;
            }
            if (http::sansCorps(codeHttp)) { corps.clear(); return true; }
        }

        std::string sortie;
        const http::EtatCorps etat =
            http::extraireCorps(std::string(brut.constData(), (size_t)brut.size()),
                                entetes, flotFerme, sortie);
        if (etat == http::EtatCorps::Complet) {
            corps = QByteArray(sortie.data(), (int)sortie.size());
            return true;
        }
        if (etat == http::EtatCorps::Malforme) {
            erreur = QStringLiteral("decoupage en blocs illisible");
            return false;
        }
        if (flotFerme) {
            erreur = entetes.contentLength >= 0
                         ? QStringLiteral("reponse incomplete : %1 octets sur %2")
                               .arg(sortie.size()).arg(entetes.contentLength)
                         : QStringLiteral("decoupage en blocs interrompu");
            return false;
        }
    }
}

} // namespace

online::Reponse TransportQt::poster(const std::string& url, const std::string& parametres) {
    online::Reponse r;

    const QUrl adresse(QString::fromStdString(url));
    const bool chiffre = adresse.scheme().compare(QLatin1String("https"), Qt::CaseInsensitive) == 0;
    const QString hote = adresse.host();
    if (hote.isEmpty()) { r.erreur = "url invalide"; tracerEchec("-", r); return r; }
    const int port = adresse.port(chiffre ? 443 : 80);
    QString chemin = adresse.path();
    if (chemin.isEmpty()) chemin = QStringLiteral("/");
    if (adresse.hasQuery()) chemin += QLatin1Char('?') + adresse.query();

    // QSslSocket herite de QTcpSocket : une seule suite de code sert aux deux schemas, la
    // poignee de main TLS en plus quand il le faut.
    std::unique_ptr<QAbstractSocket> socket;
    if (chiffre) {
        if (!QSslSocket::supportsSsl()) {
            r.erreur = "ce Qt est construit sans TLS : installez les bibliotheques OpenSSL";
            tracerEchec("tls", r);
            return r;
        }
        auto s = std::make_unique<QSslSocket>();
        s->connectToHostEncrypted(hote, (quint16)port);
        if (!s->waitForEncrypted(m_delaiMs)) {
            r.erreur = "connexion chiffree impossible vers " + hote.toStdString() +
                       " : " + s->errorString().toStdString();
            tracerEchec("connexion-tls", r);
            return r;
        }
        socket = std::move(s);
    } else {
        auto s = std::make_unique<QTcpSocket>();
        s->connectToHost(hote, (quint16)port);
        if (!s->waitForConnected(m_delaiMs)) {
            r.erreur = "connexion impossible vers " + hote.toStdString() +
                       " : " + s->errorString().toStdString();
            tracerEchec("connexion", r);
            return r;
        }
        socket = std::move(s);
    }

    const QByteArray corpsRequete = QByteArray::fromStdString(parametres);
    QByteArray requete;
    requete += "POST " + chemin.toUtf8() + " HTTP/1.1\r\n";
    requete += "Host: " + hote.toUtf8();
    if ((chiffre && port != 443) || (!chiffre && port != 80))
        requete += ':' + QByteArray::number(port);
    requete += "\r\n";
    requete += "User-Agent: Echecs-Qt\r\n";
    requete += "Content-Type: application/x-www-form-urlencoded\r\n";
    requete += "Content-Length: " + QByteArray::number(corpsRequete.size()) + "\r\n";
    requete += "Connection: close\r\n\r\n";
    requete += corpsRequete;

    if (socket->write(requete) < 0 || !socket->waitForBytesWritten(m_delaiMs)) {
        r.erreur = "envoi interrompu";
        tracerEchec(actionDe(corpsRequete).constData(), r);
        return r;
    }

    QByteArray corps;
    QString erreur;
    int code = 0;
    QByteArray entetes;
    if (!lireReponse(*socket, m_delaiMs, code, corps, erreur, &entetes)) {
        if (traceActive())
            std::fprintf(stderr, "[trace] en-tetes recus :\n%s\n",
                         entetes.isEmpty() ? "(aucun)" : entetes.constData());
        r.erreur = erreur.toStdString();
        tracerEchec(actionDe(corpsRequete).constData(), r);
        return r;
    }

    r.codeHttp = code;
    r.corps = corps.toStdString();
    r.ok = true;

    if (traceActive()) {
        const QByteArray action = actionDe(corpsRequete);
        std::fprintf(stderr, "[trace] %-18s HTTP %d  %d octets\n",
                     action.constData(), code, (int)corps.size());
        std::fprintf(stderr, "[trace]   en-tetes : %s\n",
                     QByteArray(entetes).replace("\r\n", " | ").constData());
        std::fprintf(stderr, "[trace]   corps    : %s\n", corps.constData());

        // LE POINT DECISIF. On analyse ici la chaine EXACTE que requete() va renvoyer au
        // client — r.corps, pas la QByteArray — et on dit si elle passe. Si la ligne au-dessus
        // montre un JSON valide et que celle-ci annonce un echec, c'est que le corps porte des
        // octets invisibles a l'affichage : le vidage hexadecimal les montre alors.
        const bool analysable = !json::analyser(r.corps).estNul();
        std::fprintf(stderr, "[trace]   analysable = %s  (longueur std::string = %zu)\n",
                     analysable ? "OUI" : "NON", r.corps.size());
        if (!analysable) {
            std::fprintf(stderr, "[trace]   hexa :");
            for (size_t k = 0; k < r.corps.size(); k++) {
                if (k % 24 == 0) std::fprintf(stderr, "\n[trace]    %04zu  ", k);
                std::fprintf(stderr, "%02x ", (unsigned char)r.corps[k]);
            }
            std::fprintf(stderr, "\n");
        }
    }
    return r;
}
