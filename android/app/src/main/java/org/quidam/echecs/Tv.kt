// SPDX-License-Identifier: GPL-3.0-or-later
package org.quidam.echecs

import android.app.UiModeManager
import android.content.Context
import android.content.pm.PackageManager
import android.content.res.Configuration
import androidx.compose.foundation.border
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.unit.dp

/**
 * Android TV / Google TV (Chromecast avec Google TV, Google TV Streamer…).
 *
 * L'application est la même que sur téléphone ; sur une TV seulement :
 *  - les textes sont un peu plus grands et l'écran garde une marge (lecture à distance,
 *    téléviseurs qui rognent les bords) ;
 *  - l'échiquier prend le focus, pour qu'on puisse jouer tout de suite à la télécommande.
 * La navigation aux flèches (curseur sur l'échiquier, anneau de focus sur les boutons) marche
 * partout : sur un téléphone, elle ne sert qu'avec un clavier branché.
 */
val LocalTv = staticCompositionLocalOf { false }

fun estUneTv(context: Context): Boolean {
    val ui = context.getSystemService(Context.UI_MODE_SERVICE) as? UiModeManager
    return ui?.currentModeType == Configuration.UI_MODE_TYPE_TELEVISION ||
           context.packageManager.hasSystemFeature(PackageManager.FEATURE_LEANBACK)
}

/**
 * Anneau bien visible autour de l'élément qui a le focus (télécommande, clavier). Au toucher,
 * aucun élément ne prend le focus : l'anneau n'apparaît jamais sur un téléphone.
 * À placer AVANT le modificateur qui rend l'élément cliquable (ou sur le `modifier` d'un
 * composant Material, qui l'applique à l'extérieur de sa zone cliquable).
 */
@Composable
fun Modifier.anneauFocus(forme: Shape = RoundedCornerShape(12.dp)): Modifier {
    var focus by remember { mutableStateOf(false) }
    val couleur = MaterialTheme.colorScheme.primary
    return this
        .onFocusChanged { focus = it.isFocused || it.hasFocus }
        .border(if (focus) 3.dp else 0.dp, if (focus) couleur else Color.Transparent, forme)
}
