# CMakeLists.txt — Version Qt du jeu d'echecs, pour Linux.
#
# Le MEME core/ que les versions Windows, Android et le bot : moteur, logique de partie,
# traductions, protocole en ligne et fil reseau. Seule la presentation est propre a Qt.
cmake_minimum_required(VERSION 3.16)
project(echecs-qt LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    # Sans ce defaut, cmake compile SANS optimisation : le moteur y perdrait plusieurs
    # centaines d'Elo, pour la meme raison qu'en mode Debug sous Visual Studio.
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# AUTOMOC est indispensable : FenetreEchecs declare Q_OBJECT, et sans moc le lien echouerait
# sur ses symboles de metaobjet.
set(CMAKE_AUTOMOC ON)
# AUTORCC compile echecs.qrc : l'icone est liee dans l'executable.
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network)

set(CORE ${CMAKE_CURRENT_SOURCE_DIR}/../core)
# Réseau NNUE intégré (nnue_reseau.inc, hors du dépôt Git) : téléchargé et intégré s'il manque
if(NOT EXISTS ${CORE}/engine/nnue_reseau.inc)
    execute_process(COMMAND bash ${CORE}/../nnue/reseau.sh RESULT_VARIABLE RESEAU_OK)
    if(NOT RESEAU_OK EQUAL 0)
        message(FATAL_ERROR "réseau NNUE introuvable : lancer nnue/reseau.sh")
    endif()
endif()

set(DESKTOP ${CMAKE_CURRENT_SOURCE_DIR}/../desktop)

add_executable(echecs-qt
    echecs.qrc
    src/QtMain.cpp         # fenetre Qt, toile QPainter, services de la plateforme
    src/http_qt.cpp
    src/langue_posix.h     # en-tete seul, fonction pure, teste par tests/run.sh

    # Interface commune avec la version Windows : mise en page, dessin, logique
    ${DESKTOP}/ui/AppCore.cpp
    ${DESKTOP}/ui/Lang.cpp
    ${DESKTOP}/app/SettingsQt.cpp

    ${CORE}/engine/bitboard.cpp
    ${CORE}/engine/magic.cpp
    ${CORE}/engine/board.cpp
    ${CORE}/engine/movegen.cpp
    ${CORE}/engine/zobrist.cpp
    ${CORE}/engine/eval.cpp
    ${CORE}/engine/search.cpp
    ${CORE}/engine/book.cpp
    ${CORE}/engine/nnue.cpp

    ${CORE}/game/game.cpp
    ${CORE}/game/langue.cpp

    ${CORE}/net/online.cpp
    ${CORE}/net/json.cpp
    ${CORE}/net/reseau.cpp
)

# Le binaire s'appelle "echecs" (et non "echecs-qt", le nom de la cible CMake) : c'est le nom
# que porte Exec= dans echecs.desktop et celui qu'attend la documentation.
set_target_properties(echecs-qt PROPERTIES OUTPUT_NAME echecs)

target_include_directories(echecs-qt PRIVATE ${CORE})
target_link_libraries(echecs-qt PRIVATE Qt6::Widgets Qt6::Network)

# Processeur cible : celui de la machine qui compile par défaut (AVX2 s'il l'a : le réseau du
# moteur va alors bien plus vite qu'avec le code générique). Pour un paquet ou un binaire à
# distribuer : cmake -B build -DECHECS_ARCH=x86-64-v2 (ou x86-64-v3 pour exiger AVX2) ; vide =
# aucune option -march (choix par défaut du compilateur).
set(ECHECS_ARCH "native" CACHE STRING "processeur cible (-march), vide pour aucun")

# -O3 explicitement en Release, et les avertissements utiles partout.
target_compile_options(echecs-qt PRIVATE
    $<$<CONFIG:Release>:-O3>
    -Wall -Wextra -Wno-unused-parameter
)
if(ECHECS_ARCH)
    target_compile_options(echecs-qt PRIVATE -march=${ECHECS_ARCH})
endif()

install(TARGETS echecs-qt RUNTIME DESTINATION bin)
# GNUInstallDirs fournit CMAKE_INSTALL_FULL_BINDIR, le chemin absolu du repertoire des
# binaires pour le prefixe choisi : c'est lui qui va dans la ligne Exec du lanceur.
include(GNUInstallDirs)
configure_file(echecs.desktop.in "${CMAKE_CURRENT_BINARY_DIR}/echecs.desktop" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/echecs.desktop" DESTINATION share/applications)

# L'icone dans TOUTES les tailles du theme hicolor, et non un seul PNG de 256 px.
# Un menu d'applications affiche l'icone en 48 px : reduire 256 vers 48 a la volee donne un
# resultat flou, alors qu'un rendu fait a la bonne taille reste net. Les fichiers sont
# produits par windows/icone/generer_icone.py, qui dessine a la taille demandee.
foreach(TAILLE 16 24 32 48 64 128 256)
    install(FILES icones/echecs-${TAILLE}.png
            DESTINATION share/icons/hicolor/${TAILLE}x${TAILLE}/apps
            RENAME echecs.png)
endforeach()

# Rafraichir les caches APRES l'installation. Sans cela, l'entree de menu et l'icone
# n'apparaissent qu'a la prochaine session : les bureaux lisent un index, pas les repertoires.
# Les deux commandes sont facultatives — d'ou le test de presence — et sans effet si
# l'installation va dans un prefixe que le bureau ne consulte pas.
install(CODE "
    find_program(UPD_DESKTOP update-desktop-database)
    find_program(UPD_ICONS   gtk-update-icon-cache)
    if(UPD_DESKTOP)
        execute_process(COMMAND \${UPD_DESKTOP} \"\${CMAKE_INSTALL_PREFIX}/share/applications\"
                        ERROR_QUIET RESULT_VARIABLE _ignore)
    endif()
    if(UPD_ICONS)
        execute_process(COMMAND \${UPD_ICONS} -q -t -f \"\${CMAKE_INSTALL_PREFIX}/share/icons/hicolor\"
                        ERROR_QUIET RESULT_VARIABLE _ignore)
    endif()
")
