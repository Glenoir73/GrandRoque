// SPDX-License-Identifier: GPL-3.0-or-later
// Versions des outils. Android Studio proposera peut-etre de les mettre a jour a l'ouverture :
// accepte, l'assistant s'en charge. Rien dans ce projet ne depend d'une version precise.
plugins {
    id("com.android.application") version "8.7.3" apply false
    id("org.jetbrains.kotlin.android") version "2.0.21" apply false
    // Depuis Kotlin 2.0, le compilateur Compose est un greffon de Kotlin et non plus une
    // dependance separee : il doit porter le MEME numero de version que Kotlin lui-meme.
    id("org.jetbrains.kotlin.plugin.compose") version "2.0.21" apply false
}
