# Échecs — client Linux (Qt 6)

Même moteur, mêmes règles, même protocole en ligne que les versions Windows et Android, et
**la même interface que la version Windows** : la mise en page, le dessin et la logique sont
dans `desktop/ui/AppCore.cpp`, partagé avec Windows. Ce dossier ne contient que la couche Qt.

```
linux/
  CMakeLists.txt       compile core/ + desktop/ + src/, Qt6 Widgets et Network
  src/QtMain.cpp       fenêtre sans cadre, toile QPainter, services (minuteries, menus,
                       presse-papiers, sons, mode sombre), intégration au bureau
  src/http_qt.{h,cpp}  transport HTTPS bloquant (QSslSocket) pour core/net/
  src/langue_posix.h   choix de la langue d'après LANGUAGE/LC_*/LANG, en fonction pure
  tests/run.sh         tests sans Qt →  g++ seul, rien à installer
  echecs.qrc           l'icône, embarquée dans le binaire
  echecs.desktop.in    entrée de menu (cmake --install)
  echecs.png           icône 256 px
../desktop/
  ui/AppCore.cpp       l'interface commune Windows/Linux
  ui/Lang.cpp          ses traductions (fr, en, es, de, it)
  app/SettingsQt.cpp   réglages (QSettings)
```

## Prérequis

Qt 6 (Widgets + Network), CMake 3.16 et un compilateur C++17.

```bash
# Debian, Ubuntu, Linux Mint
sudo apt install build-essential cmake qt6-base-dev libgl1-mesa-dev

# Fedora
sudo dnf install gcc-c++ cmake qt6-qtbase-devel

# Arch, Manjaro
sudo pacman -S base-devel cmake qt6-base
```

`qt6-base-dev` suffit : ni QtQuick, ni QtCharts, ni WebEngine. Qt 6.4 (Debian 12, Ubuntu
22.04 à 24.04) convient ; à partir de Qt 6.5, `QStyleHints::colorScheme()` sert à détecter le
mode sombre, et avant on interroge GNOME (`gsettings`) puis la palette. Qt 5 n'est pas pris en
charge.

## Compiler

```bash
cd linux
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
./build/echecs
```

Le binaire vise le processeur de la machine qui compile (`-march=native`) : le réseau du moteur
y profite d'AVX2. Pour un binaire à copier sur d'autres machines :
`cmake -B build -DCMAKE_BUILD_TYPE=Release -DECHECS_ARCH=x86-64-v2`.

Le type de compilation vaut `Release` par défaut si on l'omet : le moteur en `Debug` perd un
facteur dix et tombe sous les 1500 Elo au même temps de réflexion, ce qui donne l'impression
d'un bug plutôt que d'un réglage.

## Installer

Pour tout le système :

```bash
sudo cmake --install build
```

Pour le seul utilisateur courant, sans toucher au système :

```bash
cmake --install build --prefix ~/.local
```

Dans les deux cas l'application apparaît dans le menu comme n'importe quelle autre, et se
trouve en tapant « échecs », « chess » ou « schach ». Si elle ne sort pas tout de suite,
c'est le cache du bureau : voir plus bas.

Ce que l'installation dépose :

| | |
|---|---|
| `bin/echecs` | le binaire |
| `share/applications/echecs.desktop` | l'entrée de menu |
| `share/icons/hicolor/*/apps/echecs.png` | l'icône, en 16, 24, 32, 48, 64, 128 et 256 px |

Trois détails qui font la différence entre « ça marche » et « ça s'intègre ».

**Sept tailles d'icône, pas une.** Un menu d'applications affiche l'icône en 48 px. Réduire un
PNG de 256 px vers 48 à la volée donne un résultat flou ; un rendu fait à la bonne taille
reste net. Les sept fichiers sont produits par `windows/icone/generer_icone.py`, qui dessine à
la taille demandée au lieu de redimensionner.

**`StartupWMClass=echecs`**, et `setDesktopFileName("echecs")` dans `QtMain.cpp`. C'est ce qui
associe la fenêtre ouverte à l'icône du lanceur. Sans ces deux lignes, GNOME et KDE affichent
une seconde entrée générique dans la barre des tâches, à côté de celle du menu, parce qu'ils ne
font pas le rapprochement. La première sert à X11, la seconde à Wayland.

**Un chemin absolu dans `Exec`**, substitué à l'installation depuis `echecs.desktop.in`.
`Exec=echecs` dépendrait du `PATH` de la session : une installation dans `~/.local` ne
fonctionnerait qu'après une reconnexion, puisque Ubuntu n'ajoute `~/.local/bin` au `PATH` que
si ce répertoire existe déjà à l'ouverture de session.

### Si l'entrée n'apparaît pas

L'installation rafraîchit les deux caches elle-même (`update-desktop-database` et
`gtk-update-icon-cache`) quand ces outils sont présents. S'ils manquaient :

```bash
update-desktop-database ~/.local/share/applications
gtk-update-icon-cache -f -t ~/.local/share/icons/hicolor
```

Les bureaux lisent un index, pas les répertoires : sans ce rafraîchissement, l'entrée
n'apparaît qu'à la session suivante.

### Désinstaller

CMake ne génère pas de cible de désinstallation. Les fichiers étant listés ci-dessus :

```bash
rm -f  ~/.local/bin/echecs ~/.local/share/applications/echecs.desktop
rm -f  ~/.local/share/icons/hicolor/*/apps/echecs.png
```

Les réglages (niveau, thème, pseudonyme, serveur) vivent à part, dans
`~/.config/QuidamTools/Echecs.conf`.

### Sans installation

Lancé depuis le dossier de compilation, le programme crée lui-même au premier démarrage
`~/.local/share/applications/echecs.desktop` et son icône, et les met à jour si l'exécutable
est déplacé : sous Wayland, le dock et Alt+Tab prennent l'icône du fichier `.desktop`, jamais
celle de la fenêtre. Il ne touche jamais une entrée écrite par `cmake --install` ou par
l'utilisateur, et s'efface si une installation système existe. `ECHECS_NO_DESKTOP=1` désactive
ce comportement.

## Ce qui diffère de la version Windows

Rien, du point de vue de l'utilisateur, et cette fois par construction : les deux versions
exécutent le même `desktop/ui/AppCore.cpp`. La plateforme ne fournit qu'une toile de dessin
(`desktop/ui/Gfx.h`) et quelques services (`desktop/ui/Host.h`). Ce qu'elle a imposé :

**Les pièces.** Direct2D donne le contour d'un glyphe (`GetGlyphRunOutline`) puis le laisse
tracer et remplir dans l'ordre qu'on veut, ce qui reproduit le `paint-order: stroke fill` du
CSS de la version web. Qt y arrive par `QPainterPath::addText`, puis `strokePath` et `fillPath`
dans cet ordre : le contour est posé d'abord, le remplissage le recouvre de moitié. C'est la
primitive `Canvas::chessPiece`, une par plateforme.

**La barre de titre.** Elle est dessinée par l'application, avec ses menus, comme sous
Windows 11 : la fenêtre est sans cadre, et le déplacement et le redimensionnement passent par
le gestionnaire de fenêtres (`startSystemMove`, `startSystemResize`), sous X11 comme sous
Wayland.

**La langue.** La version Windows parcourt la liste **ordonnée** des langues préférées plutôt
que la seule langue de l'interface, parce qu'un utilisateur suisse peut avoir un système en
allemand tout en préférant le français. `QLocale::system()` ne rend qu'une locale et ignore
`LANGUAGE`, la liste ordonnée de Linux. `src/langue_posix.h` lit donc `LANGUAGE`, puis
`LC_ALL`, `LC_MESSAGES` et `LANG` dans l'ordre de gettext. La fonction est pure et testée
(19 cas, dont le cas suisse). La langue peut aussi être choisie dans les Paramètres.

**La persistance.** `QSettings` sous `~/.config/QuidamTools/Echecs.conf`, avec les mêmes noms
de valeurs que les clés de registre de la version Windows (`Niveau`, `ThemeDamier`, `Pseudo`,
`Serveur`…). La taille et la position de la fenêtre sont dans `EchecsFenetre.conf`, à côté.

**Les nombres.** Qt applique la locale du système au démarrage (`setlocale`) : en français,
`printf` écrirait « 1,5 ». `QtMain.cpp` remet `LC_NUMERIC` à « C » ; le JSON du jeu en ligne a de
toute façon son propre lecteur de nombres (voir le README principal, « La virgule décimale »).

**Le transport HTTPS.** `QSslSocket` en mode bloquant, dans le fil réseau de `core/net/reseau`
— et non `QNetworkAccessManager`, qui exige une boucle d'événements Qt dans ce fil. Le code est
dans `http_qt.cpp` : requête, `Content-Length` ou découpage *chunked*, et refus explicite des
redirections, pour qu'une mauvaise URL de serveur échoue bruyamment au lieu de suivre un
`Location` vers n'importe quoi.

**Les sons.** Joués par `pw-play`, `paplay` ou `aplay`, le premier présent : Qt Multimedia
n'est pas nécessaire.

## Le fil du moteur

Le moteur tourne dans un `std::thread`, jamais dans le fil d'interface, sinon la fenêtre serait
figée pendant les cinq secondes de réflexion du niveau avancé. Le résultat revient par
`Host::post`, réalisé ici par `QMetaObject::invokeMethod(..., Qt::QueuedConnection)`, la façon
sûre de rentrer dans le fil d'interface Qt depuis un fil quelconque. Un jeton invalide le
résultat d'une recherche dont la position n'est plus d'actualité — nouvelle partie, coup annulé.

**Un seul fil dans le moteur.** `search.cpp` garde son état dans des variables globales :
l'ordinateur et l'analyse continue passent par un unique fil de travail, arrêté et rejoint
avant d'en lancer un autre. Copier la position ne suffit **pas** : l'état partagé n'est pas la
position, c'est le moteur.

**La position et l'historique sont copiés sur le fil graphique**, avant le lancement, et
capturés par valeur : `Game::board()` et `Game::hashHistory()` rendent des références vers
l'état vivant du jeu.

**L'arrêt ne se perd pas.** Chaque recherche a son drapeau d'arrêt
(`definirDrapeauArret()`), armé avant le lancement du fil : un clic tombé au moment où
l'analyse redémarre l'interrompt aussitôt, au lieu d'attendre la fin de son budget de temps.

## Vérifier sans Qt

Le code commun se teste sans rien installer :

```bash
core/tests/run.sh
core/tests/run_online.sh
```

`core/tests/run.sh` finit par le fil réseau lui-même (`core/net/reseau.cpp`), qui vient d'être
sorti de `windows/src/` : avec un transport factice, il se compile et s'exécute avec g++ seul.

Et du client Qt, une partie se teste aussi :

```bash
linux/tests/run.sh
```

Trois choses y passent. Le décodage `Transfer-Encoding: chunked`, isolé dans `src/chunked.h` en
fonction de chaîne à chaîne à l'écart de la plomberie de socket, pour cette seule raison :
une erreur à cet endroit ne provoque pas d'échec visible, elle rend un JSON tronqué que le
client prendrait pour une réponse malformée du serveur. Le test y a trouvé deux défauts — les
extensions de bloc (`1a;nom=valeur`) faisaient échouer la lecture de la taille, et un flux
coupé était rendu comme un succès avec un corps partiel. Le choix de la langue, ensuite, avec
le cas suisse comme premier cas. Et un garde-fou, enfin, contre l'ambiguïté de surcharge qui a
cassé la toute première compilation : un helper local nommé `T(Txt)` entre en concurrence avec
le `const char* T(Txt)` de `langue.h`, parce qu'un namespace anonyme reste visible depuis
l'espace englobant. Le test vérifie que le motif fautif est bien rejeté, que le motif corrigé
compile, et qu'aucun appel `T(` non qualifié ne subsiste dans `linux/src`.

Le reste du client — dessin, saisie, sockets — demande les en-têtes Qt : c'est ton compilateur
qui en juge.
