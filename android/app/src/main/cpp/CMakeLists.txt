# CMakeLists.txt — compilation de la bibliotheque native par le NDK.
#
# Rien n'est duplique ici : les sources viennent de core/, le meme dossier que compile le
# projet Visual Studio. Un tuning refait sur le serveur, une correction de regle ou une
# traduction profitent donc aux deux applications a la recompilation suivante.
cmake_minimum_required(VERSION 3.22.1)
project(echecs LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Depuis android/app/src/main/cpp, cinq niveaux remontent a la racine du depot.
set(CORE ${CMAKE_CURRENT_SOURCE_DIR}/../../../../../core)
# Réseau NNUE intégré (nnue_reseau.inc, hors du dépôt Git) : téléchargé et intégré s'il manque
if(NOT EXISTS ${CORE}/engine/nnue_reseau.inc)
    execute_process(COMMAND bash ${CORE}/../nnue/reseau.sh RESULT_VARIABLE RESEAU_OK)
    if(NOT RESEAU_OK EQUAL 0)
        message(FATAL_ERROR "réseau NNUE introuvable : lancer nnue/reseau.sh")
    endif()
endif()

add_library(echecs SHARED
    jni_bridge.cpp
    jni_online.cpp

    # Logique de partie, commune a toutes les plateformes
    ${CORE}/game/game.cpp
    ${CORE}/game/langue.cpp

    # Protocole de jeu en ligne. Le MEME fichier que compile Visual Studio et que fait
    # tourner le bot : il n'existe qu'une implementation du protocole, et le transport HTTP
    # est fourni par la plateforme (ici jni_online.cpp, qui rappelle Kotlin).
    ${CORE}/net/online.cpp
    ${CORE}/net/json.cpp

    # Moteur d'echecs
    ${CORE}/engine/bitboard.cpp
    ${CORE}/engine/magic.cpp
    ${CORE}/engine/board.cpp
    ${CORE}/engine/movegen.cpp
    ${CORE}/engine/zobrist.cpp
    ${CORE}/engine/eval.cpp
    ${CORE}/engine/search.cpp
    ${CORE}/engine/book.cpp
    ${CORE}/engine/nnue.cpp
)

# Le moteur passe la quasi-totalite de son temps dans search.cpp et eval.cpp : l'optimisation
# y vaut plusieurs centaines d'Elo a budget de temps egal. -O3 plutot que le -O2 par defaut,
# la recherche profitant du deroulage de boucles.
target_compile_options(echecs PRIVATE
    $<$<CONFIG:Release>:-O3 -fno-math-errno>
    -Wall)

# log : utile pour tracer depuis le C++ avec __android_log_print pendant une mise au point.
find_library(log-lib log)
target_link_libraries(echecs ${log-lib})
