// SPDX-License-Identifier: GPL-3.0-or-later
package org.quidam.echecs;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;

/**
 * Transport HTTP du banc d'essai, en Java pur.
 *
 * C'est le PENDANT EXACT de {@code OnlineTransport.kt} côté Android : même nom de classe, même
 * paquet, même signature statique {@code poster(String, String)}, puisque jni_online.cpp les
 * résout par leur nom complet. Ce qui est validé ici — la traversée du pont, la gestion des
 * erreurs, l'encodage — l'est donc pour les deux.
 *
 * La version Android passe par OkHttp ou HttpURLConnection et parle HTTPS ; celle-ci se
 * contente de HTTP en clair, ce qui suffit pour un {@code php -S} local.
 */
public final class OnlineTransport {

    /** Rend le corps de la réponse, ou {@code null} si la requête a échoué. */
    public static String poster(String url, String parametres) {
        HttpURLConnection connexion = null;
        try {
            connexion = (HttpURLConnection) new URL(url).openConnection();
            connexion.setRequestMethod("POST");
            connexion.setRequestProperty("Content-Type", "application/x-www-form-urlencoded");
            connexion.setConnectTimeout(10000);
            connexion.setReadTimeout(10000);
            connexion.setDoOutput(true);

            byte[] corps = parametres.getBytes(StandardCharsets.UTF_8);
            try (OutputStream sortie = connexion.getOutputStream()) {
                sortie.write(corps);
            }

            // api.php répond en JSON même pour ses erreurs applicatives (401, 409...) : il
            // faut donc lire le flux d'erreur aussi, sans quoi le client ne verrait qu'une
            // panne réseau là où le serveur a donné une raison précise.
            int code = connexion.getResponseCode();
            InputStream entree = (code >= 400) ? connexion.getErrorStream()
                                               : connexion.getInputStream();
            if (entree == null) return null;

            ByteArrayOutputStream accumulateur = new ByteArrayOutputStream();
            byte[] tampon = new byte[4096];
            int lus;
            while ((lus = entree.read(tampon)) > 0) accumulateur.write(tampon, 0, lus);
            entree.close();
            return accumulateur.toString(StandardCharsets.UTF_8);

        } catch (Exception e) {
            // Rendre null plutôt que laisser filer l'exception : jni_online.cpp la
            // traduirait en erreur de transport, mais une exception Java traversant du C++
            // laisse la JVM dans un état invalide au prochain appel JNI.
            return null;
        } finally {
            if (connexion != null) connexion.disconnect();
        }
    }

    private OnlineTransport() {}
}
