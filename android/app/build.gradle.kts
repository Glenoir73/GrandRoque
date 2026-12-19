// SPDX-License-Identifier: GPL-3.0-or-later
plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("org.jetbrains.kotlin.plugin.compose")
}

android {
    namespace = "org.quidam.echecs"
    compileSdk = 35

    defaultConfig {
        // Adresse par défaut du serveur en ligne : echecs.serveur dans android/local.properties
        // (fichier local, hors de Git), sinon un exemple.
        val proprietes = java.util.Properties()
        val fichierLocal = rootProject.file("local.properties")
        if (fichierLocal.exists()) fichierLocal.inputStream().use { proprietes.load(it) }
        val serveur = proprietes.getProperty("echecs.serveur", "https://example.org/echecs/api.php")
        buildConfigField("String", "SERVEUR_PAR_DEFAUT", "\"$serveur\"")
        applicationId = "org.quidam.echecs"
        minSdk = 24
        targetSdk = 35
        versionCode = 1
        versionName = "1.0"

        // arm64-v8a couvre tous les telephones en circulation et le Play Store l'exige.
        // x86_64 ne sert qu'a l'emulateur. armeabi-v7a serait necessaire pour des appareils
        // d'avant 2017 seulement, au prix d'un APK plus gros.
        // armeabi-v7a : le Chromecast avec Google TV (et d'autres boîtiers Android TV) n'a qu'un
        // système 32 bits ; sans cette architecture, il refuse l'APK comme « incompatible ».
        // Le moteur est portable (la version web, en wasm32, le prouve déjà).
        ndk { abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64") }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }

    buildTypes {
        debug {
            // LE REGLAGE LE PLUS IMPORTANT DE CE FICHIER.
            // Par defaut Gradle compile le code natif en -O0 pour la variante debug, celle que
            // produit le bouton Run. Le moteur y perdrait plusieurs centaines d'Elo, exactement
            // comme en mode Debug sous Visual Studio. On force donc l'optimisation : on garde
            // l'installation en un clic ET un moteur a pleine force.
            // Pour verifier que cela fonctionne, compare la profondeur atteinte au niveau
            // Avance avec et sans cette ligne : elle doit a peu pres doubler.
            externalNativeBuild { cmake { arguments += "-DCMAKE_BUILD_TYPE=Release" } }
        }
        release {
            isMinifyEnabled = false
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions { jvmTarget = "17" }
    buildFeatures { compose = true; buildConfig = true }
}

dependencies {
    implementation(platform("androidx.compose:compose-bom:2024.10.01"))
    implementation("androidx.compose.ui:ui")
    implementation("androidx.compose.ui:ui-graphics")
    implementation("androidx.compose.material3:material3")
    implementation("androidx.activity:activity-compose:1.9.3")
    implementation("androidx.lifecycle:lifecycle-viewmodel-compose:2.8.7")
    implementation("androidx.lifecycle:lifecycle-runtime-ktx:2.8.7")
    implementation("androidx.lifecycle:lifecycle-runtime-compose:2.8.7")
    // Icônes des boutons (nouvelle partie, annuler, indice, abandon…), comme la version Dames
    implementation("androidx.compose.material:material-icons-extended")
    debugImplementation("androidx.compose.ui:ui-tooling")
}
