// SPDX-License-Identifier: GPL-3.0-or-later
package org.quidam.echecs

import android.media.AudioManager
import android.media.ToneGenerator

/**
 * Sons des coups (option « Sons » des Paramètres), comme dans l'application Dames : un bip
 * court pour un coup, un double bip pour une prise. Aucun fichier son : les tonalités viennent
 * du générateur du système.
 */
object Sons {
    private var generateur: ToneGenerator? = null

    fun coup(prise: Boolean) {
        // Le générateur peut être indisponible (appareil sans sortie audio, trop de pistes
        // ouvertes) : un son manqué ne doit jamais gêner la partie.
        try {
            val g = generateur ?: ToneGenerator(AudioManager.STREAM_MUSIC, 60).also { generateur = it }
            g.startTone(if (prise) ToneGenerator.TONE_PROP_BEEP2 else ToneGenerator.TONE_PROP_BEEP, 80)
        } catch (_: Exception) {
            generateur = null
        }
    }

    /** Une prise a eu lieu si l'échiquier compte une pièce de moins. */
    fun estPrise(avant: String, apres: String): Boolean =
        apres.count { it != '.' } < avant.count { it != '.' }
}
