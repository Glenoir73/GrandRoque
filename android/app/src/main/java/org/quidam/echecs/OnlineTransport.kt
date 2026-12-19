// SPDX-License-Identifier: GPL-3.0-or-later
package org.quidam.echecs

import java.io.ByteArrayOutputStream
import java.net.HttpURLConnection
import java.net.URL

/**
 * Transport HTTP du jeu en ligne, appelé **depuis le C++** par `jni_online.cpp`.
 *
 * ### Pourquoi le transport est ici et non en C++
 *
 * `online::Transport` est volontairement abstrait, et chaque plateforme l'implémente avec ce
 * qu'elle a : WinHTTP sous Windows, des sockets pour le bot. L'écrire en C++ sous Android
 * obligerait à embarquer de quoi faire du TLS, que le NDK ne fournit pas. En passant par
 * Kotlin, le chiffrement, les proxys et la permission réseau sont l'affaire d'Android, et le
 * protocole partagé continue d'ignorer où il tourne.
 *
 * ### Contrat avec le C++
 *
 * Le nom du paquet, celui de la classe et la signature de [poster] sont résolus par JNI à
 * partir de leur nom complet : les changer ici casse `jni_online.cpp` sans que rien ne le
 * signale à la compilation. Le pendant exact de ce fichier existe en Java dans
 * `android/jnitest/`, ce qui permet d'éprouver la traversée du pont sans Android.
 *
 * Appelé depuis un thread de travail, jamais depuis le fil principal : Android lèverait
 * `NetworkOnMainThreadException`.
 */
object OnlineTransport {

    /** Corps de la réponse, ou `null` si la requête a échoué. */
    @JvmStatic
    fun poster(url: String, parametres: String): String? {
        var connexion: HttpURLConnection? = null
        return try {
            connexion = (URL(url).openConnection() as HttpURLConnection).apply {
                requestMethod = "POST"
                setRequestProperty("Content-Type", "application/x-www-form-urlencoded")
                connectTimeout = 10_000
                readTimeout = 10_000
                doOutput = true
            }
            connexion.outputStream.use { it.write(parametres.toByteArray(Charsets.UTF_8)) }

            // api.php répond en JSON même pour ses erreurs applicatives (401, 409…) : il faut
            // donc lire aussi le flux d'erreur, sans quoi le client verrait une panne réseau
            // là où le serveur a donné une raison précise, « pas votre tour » par exemple.
            val entree = if (connexion.responseCode >= 400) connexion.errorStream
                         else connexion.inputStream
            entree?.use { flux ->
                val accumulateur = ByteArrayOutputStream()
                flux.copyTo(accumulateur)
                accumulateur.toString(Charsets.UTF_8.name())
            }
        } catch (e: Exception) {
            // Rendre null plutôt que laisser filer l'exception : une exception Java qui
            // traverse du C++ laisse la JVM dans un état invalide au prochain appel JNI.
            null
        } finally {
            connexion?.disconnect()
        }
    }
}
