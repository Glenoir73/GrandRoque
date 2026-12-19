// SPDX-License-Identifier: GPL-3.0-or-later
package org.quidam.echecs

import android.graphics.Paint
import android.graphics.Typeface
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.focusable
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.input.pointer.pointerInput

/**
 * Couleurs des pièces et des repères, communes à toutes les versions (Windows, Linux, web) :
 *  - vert : la pièce choisie (case teintée) et ses coups (point, ou anneau pour une prise) ;
 *  - bleu : le meilleur coup ou l'indice (case de départ teintée et cerclée, arrivée en point
 *    ou en anneau) — toucher l'arrivée bleue joue le coup ;
 *  - jaune : le dernier coup ; rouge : le roi en échec.
 */
object Palette {
    val pieceBlancheFond  = Color(0xFFF8FAFC)
    val pieceBlancheTrait = Color(0xFF1F2937)
    val pieceNoireFond    = Color(0xFF111827)
    val pieceNoireTrait   = Color(0xFFC2C7D0)

    fun vert(nuit: Boolean) = if (nuit) Color(0xFF4ADE80) else Color(0xFF22C55E)
    fun bleu(nuit: Boolean) = if (nuit) Color(0xFF60A5FA) else Color(0xFF3B82F6)
    val dernierCoup = Color(0x61FACC15)
    /** Curseur de la télécommande : orange, pour ne se confondre ni avec le vert ni avec le bleu. */
    val curseur     = Color(0xFFF59E0B)
    val echec       = Color(0xF2EF4444)
}

/** Ce qu'il faut pour dessiner l'échiquier : un instantané, jamais le moteur lui-même. */
data class VueDamier(
    val plateau: String,
    val blancEnBas: Boolean,
    val selection: Int? = null,
    val destinations: List<Int> = emptyList(),
    val dernierCoup: Coup? = null,
    val caseEchec: Int = -1,
    /** Coup montré en bleu (meilleur coup ou indice), ou `null`. */
    val bleu: Coup? = null,
    val coordonnees: Boolean = true,
    val theme: ThemeDamier = ThemesDamier[0],
    val nuit: Boolean = false,
)

// Glyphes PLEINS pour les deux camps : seules les couleurs les distinguent. U+FE0E force le
// rendu texte (et non emoji) de ces caractères.
private const val VS15 = "︎"
private val GLYPHES = mapOf(
    'k' to "♚$VS15", 'q' to "♛$VS15", 'r' to "♜$VS15",
    'b' to "♝$VS15", 'n' to "♞$VS15", 'p' to "♟$VS15",
)

/** Une arrivée est une prise si la case est occupée, ou si un pion change de colonne (en passant). */
fun estPrise(plateau: String, de: Int, vers: Int): Boolean =
    plateau[vers] != '.' || (plateau[de].lowercaseChar() == 'p' && de % 8 != vers % 8)

/**
 * L'échiquier. Au toucher, une case touchée est transmise à [onCase].
 *
 * **Télécommande (Android TV / Google TV) ou clavier** : quand l'échiquier a le focus, un
 * curseur orange se déplace aux flèches et OK touche la case sous le curseur, exactement comme
 * un doigt. Au bord, la flèche n'est pas consommée : le focus passe aux boutons voisins. Sans
 * focus (téléphone en usage tactile), le curseur n'existe pas et rien ne change.
 */
@Composable
fun ChessBoard(
    vue: VueDamier,
    onCase: (Int) -> Unit,
    modifier: Modifier = Modifier,
    demandeFocus: FocusRequester? = null,
) {
    var curseur by remember { mutableStateOf<Int?>(null) }
    var aLeFocus by remember { mutableStateOf(false) }
    // Case de départ du curseur : la pièce choisie, sinon le pion du roi du joueur (e2 / e7)
    fun caseInitiale(): Int = vue.selection ?: if (vue.blancEnBas) 12 else 52

    fun deplacer(dLigne: Int, dColonne: Int): Boolean {
        val (l, c) = ecranDepuisCase(curseur ?: caseInitiale(), vue.blancEnBas)
        val nl = l + dLigne
        val nc = c + dColonne
        if (nl !in 0..7 || nc !in 0..7) return false   // au bord : le focus peut sortir
        curseur = caseDepuisEcran(nl, nc, vue.blancEnBas)
        return true
    }

    Canvas(
        modifier = modifier
            .fillMaxWidth()
            .aspectRatio(1f)
            .then(if (demandeFocus != null) Modifier.focusRequester(demandeFocus) else Modifier)
            .onFocusChanged {
                aLeFocus = it.isFocused
                if (it.isFocused && curseur == null) curseur = caseInitiale()
            }
            .onKeyEvent { ev ->
                if (ev.type != KeyEventType.KeyDown) return@onKeyEvent false
                when (ev.key) {
                    Key.DirectionUp -> deplacer(-1, 0)
                    Key.DirectionDown -> deplacer(1, 0)
                    Key.DirectionLeft -> deplacer(0, -1)
                    Key.DirectionRight -> deplacer(0, 1)
                    Key.DirectionCenter, Key.Enter, Key.NumPadEnter -> {
                        onCase(curseur ?: caseInitiale().also { curseur = it })
                        true
                    }
                    else -> false
                }
            }
            .focusable()
            .pointerInput(vue.blancEnBas) {
                detectTapGestures { position ->
                    val cote = size.width / 8f
                    val colonne = (position.x / cote).toInt().coerceIn(0, 7)
                    val ligne = (position.y / cote).toInt().coerceIn(0, 7)
                    onCase(caseDepuisEcran(ligne, colonne, vue.blancEnBas))
                }
            }
    ) {
        val cote = size.width / 8f
        val vert = Palette.vert(vue.nuit)
        val bleu = Palette.bleu(vue.nuit)
        fun coin(sq: Int): Offset {
            val (l, c) = ecranDepuisCase(sq, vue.blancEnBas)
            return Offset(c * cote, l * cote)
        }
        fun centre(sq: Int) = coin(sq) + Offset(cote / 2, cote / 2)
        val taille = Size(cote, cote)

        for (sq in 0 until 64) {
            val claire = (sq % 8 + sq / 8) % 2 == 1
            drawRect(if (claire) vue.theme.claire(vue.nuit) else vue.theme.sombre(vue.nuit), coin(sq), taille)
            if (sq == vue.dernierCoup?.de || sq == vue.dernierCoup?.vers) drawRect(Palette.dernierCoup, coin(sq), taille)
            if (sq == vue.caseEchec) {
                drawRect(
                    Brush.radialGradient(
                        0f to Palette.echec, 0.4f to Palette.echec.copy(alpha = 0.55f), 0.72f to Color.Transparent,
                        center = centre(sq), radius = cote * 0.72f,
                    ),
                    coin(sq), taille,
                )
            }
            if (sq == vue.selection) drawRect(vert.copy(alpha = 0.42f), coin(sq), taille)
            if (sq == vue.bleu?.de) {
                drawRect(bleu.copy(alpha = 0.34f), coin(sq), taille)
                val e = cote * 0.06f
                drawRect(bleu, coin(sq) + Offset(e / 2, e / 2), Size(cote - e, cote - e), style = Stroke(e))
            }
        }

        if (vue.coordonnees) {
            for (i in 0 until 8) {
                val caseBas = caseDepuisEcran(7, i, vue.blancEnBas)
                val caseGauche = caseDepuisEcran(i, 0, vue.blancEnBas)
                etiquette(('a' + caseBas % 8).toString(), (i + 1) * cote - cote * 0.06f, 8 * cote - cote * 0.06f,
                          cote, caseBas, droite = true, vue = vue)
                etiquette((caseGauche / 8 + 1).toString(), cote * 0.06f, i * cote + cote * 0.22f,
                          cote, caseGauche, droite = false, vue = vue)
            }
        }

        for (sq in 0 until 64) {
            val c = vue.plateau[sq]
            if (c == '.') continue
            val o = centre(sq)
            dessinerPiece(c, o.x, o.y, cote)
        }

        // Repères par-dessus les pièces pour rester visibles
        val depart = vue.selection
        for (sq in vue.destinations) {
            val prise = depart != null && estPrise(vue.plateau, depart, sq)
            if (prise) drawCircle(vert.copy(alpha = 0.8f), cote * 0.425f, centre(sq), style = Stroke(cote * 0.075f))
            else {
                drawCircle(Color(0x2E000000), cote * 0.15f + 2f, centre(sq))
                drawCircle(vert.copy(alpha = 0.85f), cote * 0.15f, centre(sq))
            }
        }
        vue.bleu?.let { b ->
            if (b.vers !in vue.destinations) {
                if (estPrise(vue.plateau, b.de, b.vers))
                    drawCircle(bleu, cote * 0.425f, centre(b.vers), style = Stroke(cote * 0.075f))
                else {
                    drawCircle(Color(0x59FFFFFF), cote * 0.15f + 2f, centre(b.vers))
                    drawCircle(bleu, cote * 0.15f, centre(b.vers))
                }
            }
        }

        // Curseur de la télécommande, par-dessus tout le reste, seulement avec le focus
        val cur = curseur
        if (aLeFocus && cur != null) {
            val e = cote * 0.09f
            drawRect(Palette.curseur, coin(cur) + Offset(e / 2, e / 2), Size(cote - e, cote - e), style = Stroke(e))
            val f = cote * 0.02f
            drawRect(Color(0x99000000), coin(cur) + Offset(e + f / 2, e + f / 2), Size(cote - 2 * e - f, cote - 2 * e - f), style = Stroke(f))
        }
    }
}

/** Étiquette de coordonnée, dans la teinte de la case OPPOSÉE (lisible sans fond). */
private fun DrawScope.etiquette(texte: String, x: Float, y: Float, cote: Float, sq: Int, droite: Boolean, vue: VueDamier) {
    val claire = (sq % 8 + sq / 8) % 2 == 1
    val couleur = if (claire) vue.theme.sombre(vue.nuit) else vue.theme.claire(vue.nuit)
    drawIntoCanvas { canvas ->
        val pinceau = Paint().apply {
            isAntiAlias = true
            textSize = cote * 0.20f
            typeface = Typeface.DEFAULT_BOLD
            textAlign = if (droite) Paint.Align.RIGHT else Paint.Align.LEFT
            color = couleur.toArgb()
        }
        canvas.nativeCanvas.drawText(texte, x, y, pinceau)
    }
}

/** Dessine une pièce : trait d'abord, remplissage par-dessus (comme `paint-order: stroke fill`). */
internal fun DrawScope.dessinerPiece(piece: Char, cx: Float, cy: Float, cote: Float) {
    val glyphe = GLYPHES[piece.lowercaseChar()] ?: return
    val blanche = piece.isUpperCase()
    drawIntoCanvas { canvas ->
        val pinceau = Paint().apply {
            isAntiAlias = true
            textSize = cote * 0.78f
            textAlign = Paint.Align.CENTER
            typeface = Typeface.DEFAULT
        }
        val m = pinceau.fontMetrics
        val base = cy - (m.ascent + m.descent) / 2f
        pinceau.style = Paint.Style.STROKE
        pinceau.strokeWidth = cote * 0.024f
        pinceau.color = (if (blanche) Palette.pieceBlancheTrait else Palette.pieceNoireTrait).toArgb()
        canvas.nativeCanvas.drawText(glyphe, cx, base, pinceau)
        pinceau.style = Paint.Style.FILL
        pinceau.color = (if (blanche) Palette.pieceBlancheFond else Palette.pieceNoireFond).toArgb()
        canvas.nativeCanvas.drawText(glyphe, cx, base, pinceau)
    }
}

/** Glyphe plein d'une pièce, pour les pièces prises et la boîte de promotion. */
fun glyphe(piece: Char): String = GLYPHES[piece.lowercaseChar()] ?: ""

// ===== Conversion case <-> position à l'écran (LERF : a1 = 0, h1 = 7, a8 = 56) =====

private fun ecranDepuisCase(sq: Int, blancEnBas: Boolean): Pair<Int, Int> {
    val rangee = sq / 8
    val colonne = sq % 8
    return if (blancEnBas) (7 - rangee) to colonne else rangee to (7 - colonne)
}

private fun caseDepuisEcran(ligne: Int, colonne: Int, blancEnBas: Boolean): Int =
    if (blancEnBas) (7 - ligne) * 8 + colonne else ligne * 8 + (7 - colonne)
