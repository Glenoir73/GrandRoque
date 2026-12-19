# Échecs — Windows, Linux, Android, web

Un moteur d'échecs C++ (GrandRoque) et quatre façons d'y jouer. L'évaluation est un réseau de
neurones NNUE ((768×8 seaux de roi → 1536)×2 → SCReLU → 8 seaux de sortie), entraîné avec bullet
et intégré à tous les exécutables (`core/engine/nnue_reseau.inc`, préparé par `nnue/reseau.sh`,
voir `nnue/README.md`). Seule une connaissance des finales élémentaires (roi + pion contre roi
exact, guidage vers le mat) complète le réseau. Les niveaux gardent leurs réglages (profondeur
plafonnée, tolérance sur le choix du coup). L'essentiel du code est commun.

Licence : GPL v3 ou ultérieure (fichier `LICENSE`), sauf Fathom (`core/engine/fathom/`, MIT).
Présentation en anglais : `README.md`.

```
core/                  la source de vérité, partagée
  engine/              bitboards magiques, négamax, quiescence, table de transposition
  game/                règles de partie, notation, annulation, traductions
  net/                 client du protocole de jeu en ligne, analyseur JSON
  tests/               bancs d'essai portables →  core/tests/run.sh, run_online.sh
desktop/               interface de bureau COMMUNE à Windows et Linux
  ui/                  mise en page, dessin, logique (AppCore), traductions (Lang)
  app/                 réglages : registre (Windows) ou QSettings (Linux)
windows/               fenêtre Win32 + toile Direct2D   →  Echecs.sln
linux/                 fenêtre Qt 6 + toile QPainter    →  cmake -B build && cmake --build build
uci/                   adaptateur UCI + outil de match  →  uci/build.sh
android/               interface Kotlin + Compose   →  ouvrir android/ dans Android Studio
  jnitest/             test du pont JNI sans Android →  android/jnitest/run.sh
web/                   version navigateur : index.html + moteur WASM dans un Web Worker
  wasm/                API du moteur pour le navigateur →  web/build_wasm.sh
```

| | lignes | compilé par |
|---|---|---|
| `core/` | 3 134 | MSVC, Clang (NDK), g++, Emscripten |
| `desktop/` | 3 700 | MSVC, g++, Clang |
| `windows/` | 910 | MSVC |
| `linux/` | 940 | g++, Clang |
| `uci/` | 346 | g++, Clang, MSVC |
| `android/` | ~2 900 | Clang (NDK) + Kotlin |

Un nouveau réseau (`reseau/`, voir `nnue/README.md`) profite à toutes les applications à la
recompilation suivante. Même chose pour une correction de règle ou une traduction : elles
vivent dans `core/game/`.

---

## Compiler

### Windows

Ouvrir `Echecs.sln`, choisir **Release** / **x64**, `Ctrl+Maj+B`. Le binaire sort dans
`build\x64\Release\Echecs.exe` — un seul fichier, aucun redistribuable (runtime statique).

Charges de travail requises : **Développement Desktop en C++**. Direct2D et DirectWrite font
partie du SDK Windows, il n'y a rien d'autre à installer.

### Linux

```bash
sudo apt install build-essential cmake qt6-base-dev libgl1-mesa-dev   # Debian, Ubuntu
cd linux && cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j$(nproc)
./build/echecs
```

Qt 6.5 ou plus récent, Widgets et Network seulement. Pour l'installer et le voir apparaître
dans le menu des applications, `sudo cmake --install build`, ou
`cmake --install build --prefix ~/.local` pour le seul utilisateur courant — entrée de menu,
icône en sept tailles et caches du bureau rafraîchis. Détails et autres distributions dans
`linux/README.md`.

### Android

Ouvrir le dossier `android/` dans **Android Studio**, puis `Tools > SDK Manager > SDK Tools` et
cocher **NDK (Side by side)** et **CMake**. Rien d'autre : le compilateur C++ (Clang) vient du
NDK, le compilateur Kotlin du greffon Gradle, le JDK d'Android Studio.

Pour installer sur un téléphone : activer le mode développeur (`Paramètres > À propos`, taper
sept fois sur « Numéro de build »), puis le **débogage USB** dans les options pour les
développeurs. Brancher, accepter l'autorisation, appuyer sur **Run**.

Pour produire un fichier distribuable : `Build > Generate Signed App Bundle / APK > APK`, en
créant une clé de signature la première fois.

> **Le piège du mode debug.** Gradle compile le code natif en `-O0` pour la variante debug,
> celle que produit le bouton Run — le moteur y perdrait plusieurs centaines d'Elo, exactement
> comme en mode Debug sous Visual Studio. `app/build.gradle.kts` force donc
> `-DCMAKE_BUILD_TYPE=Release` pour la variante debug : on garde l'installation en un clic
> **et** un moteur à pleine force. Pour vérifier que cela fonctionne, compare la profondeur
> atteinte au niveau Avancé avec et sans cette ligne.

Le dépôt ne contient pas `gradle/wrapper/gradle-wrapper.jar` (un binaire). Android Studio le
régénère à la première ouverture ; en ligne de commande, `gradle wrapper` une fois suffit.

### Vérifier le code commun

```bash
core/tests/run.sh             # règles, notation, annulation, traductions, PUIS le fil réseau
core/tests/run_online.sh      # le protocole en ligne, contre un vrai api.php lancé en local
core/tests/run_reseau_reel.sh # le FIL réseau, contre un vrai api.php ET un vrai bot
core/tests/locale_fr.sh       # à sourcer : met les binaires testés sous une locale à virgule
uci/test_uci.py               # le protocole UCI, validé par python-chess
uci/match.py                  # un match entre deux moteurs, avec l'écart d'Elo et sa marge
linux/tests/run.sh            # le décodage HTTP par blocs du transport Qt, sans Qt
android/jnitest/run.sh        # le pont JNI du jeu solo, sans Android
android/jnitest/run_online.sh # le pont JNI du jeu EN LIGNE, contre un vrai api.php et un vrai bot
bot/test_bot.sh               # le bot de bout en bout
```

`run_online.sh` démarre `php -S` sur une copie d'`api.php`, instancie **deux** clients dans le
même processus, les fait se découvrir dans le lobby, se défier, puis jouer le mat du berger
coup par coup. Chaque étape est vérifiée côté serveur, puisque c'est lui qui arbitre. Les
erreurs de conversion de coordonnées, de reconstruction FEN ou de machine à états se voient
ainsi immédiatement, sans Windows.

`core/tests/run.sh` finit par le **fil réseau** lui-même, avec un transport factice : depuis
qu'il vit dans `core/net/` et reçoit son transport en paramètre, il se compile et s'exécute
avec g++ seul. Le test vérifie que le transport injecté est bien celui qui sert, que le
notificateur est appelé **depuis le fil réseau** — la garantie sur laquelle reposent
`PostMessage` sous Windows et le signal en file d'attente sous Qt — et que la destruction joint
le fil sans interblocage.

`run_reseau_reel.sh` comble le trou entre les deux précédents. `run_online.sh` exerce le
**protocole**, en pilotant `online::Client` pas à pas ; `test_reseau.cpp` exerce le **fil**,
avec un transport factice. Entre les deux manquait le fil branché sur un vrai serveur, avec un
vrai bot en face — c'est-à-dire la machine à états telle que l'interface la voit. Le test ne
regarde que l'**instantané**, jamais le client, puisque c'est l'instantané et lui seul que
l'interface affiche : connexion, apparition de l'adversaire, défi, passage en partie, un coup,
sortie propre. Il est né d'un défi qui restait sans suite dans le client Qt, et il a prouvé que
le socle partagé n'y était pour rien.

`linux/tests/run.sh` couvre ce que le client Qt peut prouver sans Qt, en isolant exprès les
morceaux qui s'y prêtent. Le décodage `Transfer-Encoding: chunked` est dans
`linux/src/chunked.h`, en fonction de chaîne à chaîne, parce qu'une erreur y rend un JSON
tronqué plutôt qu'une erreur — le pire des deux ; le test y a trouvé deux défauts (extensions
de bloc `1a;nom=valeur` faisant échouer la lecture de la taille, flux coupé rendu comme un
succès). Le choix de la langue est dans `linux/src/langue_posix.h`, pour la raison expliquée
plus bas sous *Langue*. Et un garde-fou ferme la porte à l'ambiguïté de surcharge sur `T(Txt)`
qui a cassé la première compilation du client.

Le test JNI compile `jni_bridge.cpp` avec le JDK de la machine et joue une partie complète à
travers lui. Les erreurs de pont — signatures, encodage UTF-8, concurrence, références locales
JNI — se trouvent ainsi en quelques secondes, au lieu d'exiger un APK déployé sur un téléphone.

---

## Deux décisions qui structurent tout

### Le moteur ne tourne jamais sur le fil d'interface

Au niveau Avancé une recherche prend cinq secondes. Sur le fil principal, la fenêtre serait
figée et le système l'afficherait comme « ne répond pas ». Windows utilise un `std::thread` qui
prévient la fenêtre par `PostMessage` ; Android une coroutine sur `Dispatchers.Default`. Des
deux côtés, un compteur de génération fait ignorer le résultat d'une recherche rendue caduque
par une nouvelle partie ou une annulation.

Côté Android, cela va plus loin : **toutes** les fonctions du pont JNI prennent un mutex, que
la recherche détient pendant toute sa durée. Si l'écran appelait `ChessEngine.plateau()` pour
se redessiner, le fil principal resterait bloqué dessus. L'interface ne lit donc jamais le
moteur : elle lit `EtatPartie`, un instantané que `GameViewModel` rafraîchit après chaque
opération, toujours depuis un thread de travail. C'est la règle à retenir en ajoutant un écran.

`ChessEngine.arreter()` est la seule exception : elle ne prend pas le mutex, parce que son
rôle est justement d'interrompre celui qui le détient. Elle ne touche qu'un drapeau atomique.

### Le moteur n'est pas réentrant, et un seul fil peut y entrer

`search.cpp` garde son état dans des variables globales : la table de transposition, `g_history`
(les hachages de la partie **et** du chemin de recherche courant), les coups tueurs, la table
d'historique. Deux fils à l'intérieur en même temps font des `push_back` et des `pop_back`
concurrents sur `g_history`, dont la réallocation laisse l'autre fil parcourir de la mémoire
libérée. Copier la position n'y change rien, et c'est le piège : chaque fil a bien sa copie du
`Board`, ce qui donne l'illusion de l'indépendance. L'état partagé n'est pas la position, c'est
le moteur.

Les clients ont donc deux règles. Un **seul fil** entre dans le moteur à la fois — `g_mutex`
sous Android ; sur le bureau, un unique fil de travail, toujours rejoint avant d'en lancer un
autre (`App::startJob` / `App::cancelJob` dans `desktop/ui/AppCore.cpp`). Et l'évaluation n'est
**jamais** lancée quand une recherche va démarrer : sur un coup normal, le score de la barre
vient de la recherche elle-même (`scoreCp`), pas d'un second calcul. Elle ne sert qu'aux
positions stables — après une annulation, ou en ligne, où le moteur ne joue pas.

Cette règle a coûté un plantage. Le client Qt appelait l'évaluation et la recherche coup sur
coup à chaque coup joué, et tombait en « erreur de segmentation » au premier. En allant
corriger, le même enchaînement s'est révélé dans le client Windows, chemin « annuler le
coup » : il évaluait d'abord, puis relançait éventuellement la recherche par un filet de
sécurité. La branche ne se déclenche quasiment jamais — après une annulation c'est au joueur —
d'où une faute restée invisible pendant toute la vie du programme. Corrigée aussi, et
`linux/tests/run.sh` vérifie désormais sous ThreadSanitizer que le motif sérialisé traverse le
moteur sans course.

### Recherche multicœur (Lazy SMP)

À l'intérieur d'une recherche, le moteur lance lui-même des fils auxiliaires : c'est une
affaire interne à `searchBestMove`, la règle « un seul fil client » ci-dessus reste vraie.
Tous les fils partagent la table de transposition, sans verrou (chaque entrée est vérifiée par
un XOR clé/données, une écriture déchirée est simplement rejetée). Chaque fil a son propre état
(`EtatFil` : coups tueurs, historique, chemin de recherche, pile d'accumulateurs NNUE reliée au
`Board` par `Board::nnue`). Les auxiliaires parcourent l'arbre à des profondeurs décalées et
remplissent la table ; seul le fil principal choisit le coup. Le destructeur de `GroupeFils`
arrête et rejoint les auxiliaires avant le retour de `searchBestMove`.

Nombre de fils par défaut (`Game::initEngineOnce`) : `cœurs − 1` (8 au plus) sous Windows et
Linux, `cœurs / 2` (4 au plus) sous Android, 1 en WebAssembly (pas de fils, `#ifndef
__EMSCRIPTEN__`), 1 pour le bot (un serveur peut en faire tourner plusieurs) et 1 par défaut
dans l'adaptateur UCI (option `Threads`). Seuls le niveau Avancé, l'analyse et l'indice en
profitent ; les niveaux bridés (`searchAllRootMoves`) restent sur un fil, leur force ne change
donc pas. Sur 2 cœurs, 2 fils doublent le nombre de nœuds par seconde et gagnent environ un
niveau de profondeur à temps égal.

---

### L'interface est dessinée à la main sur le bureau, et écrite une seule fois

Les contrôles communs de Windows (`BUTTON`, `COMBOBOX`, `LISTBOX`) ne suivent pas le mode
sombre : ils restent blancs quel que soit le réglage du système. D'où le choix de tout dessiner,
pour que l'interface entière obéisse à une seule palette — Direct2D sous Windows, QPainter
sous Linux.

Les deux clients de bureau partagent désormais **le même code d'interface**, `desktop/ui/AppCore.cpp`,
comme le jeu de dames du même auteur. Il dessine tout en pixels logiques à travers une toile
abstraite (`desktop/ui/Gfx.h`) et demande à la plateforme ce qui lui est propre à travers
`desktop/ui/Host.h` : fenêtre, minuteries, menus contextuels, presse-papiers, sons, thème du
système, réveil du fil d'interface et transport HTTP du jeu en ligne. Chaque plateforme n'a
plus qu'une couche mince — `windows/src/WinMain.cpp` (Win32 + Direct2D) et
`linux/src/QtMain.cpp` (Qt 6) — et les deux versions sont identiques par construction : une
fonction ajoutée ou un défaut corrigé l'est pour les deux.

Android n'a pas ce problème : `isSystemInDarkTheme()` suffit, Material 3 fait le reste, et la
liste des coups obtient son ascenseur gratuitement avec `LazyColumn`.

### L'interface de bureau

Barre de titre intégrée avec ses menus (**Partie**, **Édition**, **Affichage**, **Aide**),
barre de commandes à icônes, échiquier à gauche, panneau à droite, barre d'état en bas :

- **Commandes** : Nouvelle partie (avec confirmation si une partie est en cours), Annuler,
  Rétablir, Retourner l'échiquier (vous prenez les Noirs, l'ordinateur ouvre), Jouer en ligne,
  Indice, niveau de l'IA et Paramètres. Si les libellés ne tiennent pas (fenêtre étroite,
  langue aux mots longs), le libellé du niveau disparaît d'abord, puis les boutons passent en
  icônes seules. Sous 1 100 pixels de large, le panneau passe en onglets.
- **Panneau** : les deux joueurs (badge « Au trait », avantage matériel et pièces prises),
  l'**évaluation** continue du moteur pendant votre tour (score, barre, profondeur, mat en N)
  et la liste des coups en notation algébrique.
- **Aides**, sur le même code couleur que le jeu de dames : la pièce sélectionnée et ses
  destinations en **vert** (point sur une case libre, anneau sur une prise), le **meilleur
  coup** et l'**Indice** en **bleu** ; un clic sur une destination joue le coup. Promotion :
  choix de la pièce dans une colonne au-dessus de la case, ou dame automatique (option).
- **Paramètres** : thème (système, clair, sombre), couleur de l'échiquier (vert, bois, bleu,
  gris, brun), coordonnées, animations, promotion automatique, évaluation, meilleur coup,
  sons, niveau et langue de l'interface (système ou l'une des cinq).
- **Presse-papiers** : copier la partie (PGN, notation anglaise comme l'exige le format),
  copier la position (FEN), coller une position FEN pour la jouer contre l'ordinateur.

| Raccourci | |
|---|---|
| Ctrl+N, F2 | nouvelle partie |
| Ctrl+Z / Ctrl+Y | annuler / rétablir |
| Ctrl+R | retourner l'échiquier (nouvelle partie) |
| Ctrl+I | indice |
| Ctrl+Entrée | faire jouer l'ordinateur tout de suite |
| Ctrl+L | jouer en ligne |
| Ctrl+Maj+C, Ctrl+V | copier la partie (PGN), coller une position (FEN) |
| Ctrl+, | paramètres |
| F1 | règles |
| Alt, F10, Alt+lettre | menus |

L'analyse continue et l'ordinateur passent par **un seul fil de travail à la fois**, toujours
arrêté et rejoint avant d'en lancer un autre : c'est la règle de la section précédente. Deux
précautions s'y ajoutent. L'arrêt passe par un drapeau propre à chaque recherche
(`definirDrapeauArret()` dans `core/engine/search.h`), armé avant le lancement du fil, que le
début de la recherche ne peut pas effacer — avec `requestStop()` seul, un clic tombé au moment
où l'analyse redémarrait était perdu, et la fenêtre attendait la fin de l'analyse. Et la table
de transposition est vidée avant le coup de l'ordinateur si l'analyse a tourné : ses entrées
profondes donneraient aux niveaux bridés une vue bien plus lointaine que la leur.

---

## Compiler pour ARM64 (Windows on ARM)

La solution déclare quatre configurations : `Debug`/`Release` en `x64` et en `ARM64`. La
compilation croisée se fait **depuis une machine x64** — MSVC fournit les compilateurs croisés
— mais le binaire ARM64 ne s'y exécute pas : il faut une machine ARM64 pour l'essayer.

Un composant est à ajouter dans l'installateur de Visual Studio : les **build tools C++
ARM64/ARM64EC** du toolset utilisé. Le projet est épinglé sur `v143` (celui de VS 2022), donc
« MSVC v143 - VS 2022 C++ ARM64/ARM64EC build tools » ; si vous passez le projet au `v145`
natif de VS 2026, prendre la ligne équivalente en v145. Ensuite `ARM64` apparaît dans la liste
des plateformes, et il n'y a rien d'autre à régler : tous les réglages du projet sont
conditionnés par `$(Configuration)` et non par `$(Platform)`.

Le choix de la cible vient du **projet**, jamais de la machine : compiler sur une machine ARM64
ne bascule pas la cible pour autant. Visual Studio présélectionne la première configuration de
la solution, ici `Debug|x64`, sur x64 comme sur ARM64. Pour ne pas dépendre de la liste
déroulante :

```
msbuild Echecs.sln /p:Configuration=Release /p:Platform=ARM64
```

Un seul point du code bloquait : `__popcnt64`, dans `core/engine/bitboard.h`, est un
intrinsèque **propre à x86** et n'existe pas sur ARM64. Il est désormais remplacé par
`_CountOneBits64` sur cette cible — l'équivalent MSVC côté ARM, compilé en `CNT` + `ADDV`.
Si votre édition de MSVC ne le fournissait pas, compiler avec `ECHECS_POPCOUNT_PORTABLE`
défini bascule sur une version portable sans intrinsèque, au prix de quelques pourcents de
vitesse de recherche. Le reste du moteur n'utilise aucune instruction spécifique à x86 : les
bitboards magiques fonctionnent par multiplication, sans `PEXT` ni `BMI2`.

L'intérêt n'est pas théorique. Une machine Windows on ARM exécute déjà le binaire x64 par
émulation, mais un moteur d'échecs est entièrement lié au processeur : compiler nativement rend
la force de jeu que l'émulation coûte, à budget de temps constant.

## Jeu en ligne

Les versions de bureau rejoignent **le même serveur que la version web** et l'application Android — `api.php`, PHP et SQLite,
synchronisation par sondage, sans WebSocket. Les joueurs des deux versions partagent donc le
même lobby et peuvent se défier entre eux.

L'écran de connexion du mode en ligne comporte un champ **Serveur**, prérempli avec l'adresse
habituelle : il n'y a donc rien à faire pour s'en servir, et rien à recompiler pour pointer
ailleurs. L'adresse saisie est conservée dans la valeur chaîne `Serveur` de
`HKCU\Software\QuidamTools\Echecs` (sous Linux, la clé `Serveur` de
`~/.config/QuidamTools/Echecs.conf`), et cette valeur est supprimée dès qu'on revient au serveur
habituel — aucune adresse figée ne survit ainsi à un changement de défaut. Le dépôt ne contient
qu'une adresse d'exemple : chaque installation fixe la sienne hors de Git, dans
`core/net/serveur_local.h` (`#define ECHECS_SERVEUR_DEFAUT "https://…/echecs/api.php"`, lu par
`urlServerDefault()` de `desktop/ui/AppCore.cpp`) et, pour Android, par la ligne
`echecs.serveur=https://…/echecs/api.php` de `android/local.properties`.

En partie en ligne, « Annuler » et « Rétablir » deviennent **Réclamer la nulle** (actif quand
le serveur la déclare réclamable : triple répétition, 50 coups) et **Abandonner** (avec
confirmation) ; l'évaluation, le meilleur coup et l'Indice restent disponibles pendant votre
tour, comme sur la version web.

Deux retouches sont appliquées à ce qui est saisi, et deux seulement : un champ vidé retrouve
l'adresse par défaut, et une adresse sans schéma se voit préfixer `https://`. Au-delà, rien
n'est deviné : une adresse fautive se signale par le message d'erreur du serveur, et le champ
reste là pour la corriger.

### Attribution des couleurs

La couleur est **tirée au sort** à la création de la partie. Auparavant, le joueur qui lançait
le défi recevait les Blancs : aucune règle des échecs ne le prévoit — en tournoi les couleurs
viennent du système d'appariement, et dans un match elles sont tirées au sort puis alternées —
et cela avantageait systématiquement le défiant, tout en condamnant un bot, qui ne fait que
répondre aux défis, à ne jouer que les Noirs.

Le tirage porte sur **qui est `player1`**, et non sur le premier à jouer. La distinction est
essentielle : `player1` *est* le camp blanc partout dans `api.php` (`$isP1 ? 'white' : 'black'`),
et les Blancs commencent toujours. Une version ancienne tirait au sort le premier à jouer, ce
qui permettait aux Noirs d'ouvrir et rendait la partie incompréhensible ; échanger les deux
joueurs à la création obtient le bon résultat sans toucher à cette règle.

### Historique des coups en ligne

Le serveur ne conserve **aucune liste de coups** : la table `games` ne garde que la position
courante et un `position_history` de clés, destiné à la détection de répétition. L'historique
affiché est donc reconstruit côté client, et non reçu.

À chaque nouvelle position, le moteur local énumère les coups légaux de la position
précédente, les joue tous, et retient celui qui reproduit exactement la position reçue. Ce
n'est donc pas une approximation tirée d'une comparaison de cases : c'est le coup vérifié
contre la position du serveur, roque, prise en passant et promotion comprises. La notation
produite passe par la même fonction que le mode solo (`notationCoup`), si bien que les deux
historiques sont identiques au caractère près — ce que vérifie `core/tests/run.sh`.

La recherche va jusqu'à deux demi-coups, pour le cas où notre coup et la réponse immédiate de
l'adversaire arrivent entre deux sondages. Si aucune suite ne correspond, rien n'est ajouté :
mieux vaut un historique incomplet qu'un coup inventé.

> **`api.php` est à redéployer.** Quand un coup terminait la partie (mat, pat, nulle
> automatique), le serveur enregistrait le nouveau plateau **sans mettre `current_turn` à
> jour** : l'état final annonçait le trait au camp qui venait de jouer, alors que c'est
> l'autre qui est mat. Les clients en tirent le camp au trait, le roi en échec à surligner,
> l'évaluation et l'auteur du dernier coup — tout cela était faux dans la position finale, et
> le coup de mat restait introuvable. Corrigé dans `web/api.php`. Le client Windows sait
> néanmoins s'en passer : faute de correspondance stricte, il retente sur un seul demi-coup
> sans vérifier le trait, ce qui suffit à lever l'ambiguïté. Les deux cas sont couverts par
> `core/tests/run_online.sh`.

### Bot : un adversaire toujours disponible

`bot/` contient un bot qui tourne en service sur la VM qui sert `api.php`. C'est **un client de
plus**, qui s'enregistre, attend d'être défié et joue avec le vrai moteur : aucune ligne
d'`api.php` ne change, et le serveur ne sait pas qu'il n'est pas humain. Une unité systemd
modèle permet d'en lancer plusieurs à des niveaux différents — les quatre exemples fournis
se nomment « Ordinateur débutant » à « Ordinateur avancé ». Voir `bot/README.md`, et
`bot/test_bot.sh` qui le valide contre un vrai serveur.

**Le serveur est l'arbitre.** `api.php` embarque son propre moteur de règles : il valide chaque
coup, détecte mat, pat, triple répétition et règle des 50 coups. Le client ne lui est donc pas
cru sur parole — il propose un coup, le serveur l'accepte ou le refuse. Le moteur local ne sert
qu'à l'affichage : surligner les destinations possibles et le roi en échec.

Trois points méritent d'être connus avant de toucher à ce code :

**Les deux représentations du plateau sont différentes.** Le serveur indexe `board[rangée]
[colonne]` avec la rangée 0 en haut ; le moteur indexe les cases en LERF, `a1 = 0`. `p1` est
toujours les Blancs et occupe les rangées 6 et 7 du serveur, donc la rangée serveur `r`
correspond à la rangée d'échecs `7 - r`. Les conversions sont dans `core/net/online.h`.

**La position arrive en tableau d'objets, pas en FEN.** `online.cpp` la reconvertit en FEN pour
pouvoir la charger dans le moteur local. Les droits de roque ne sont pas transmis : ils se
déduisent des drapeaux `hasMoved` du roi et des tours, exactement comme le fait `positionKey()`
côté PHP.

**`Game::initEngineOnce()` est obligatoire**, même en mode en ligne où aucune recherche n'est
jamais lancée : la génération des coups légaux a besoin des tables d'attaque et des bitboards
magiques. L'oubli se solde par un plantage dans `bishopAttacks`.

Le sondage est **adaptatif** : toutes les 2 s dans le lobby, toutes les 3 s quand c'est à nous
de jouer — rien ne peut changer sauf un abandon — et toutes les secondes quand on attend le
coup de l'adversaire. Il sert aussi de signe de vie : sans lui, le serveur déclare la session
expirée au bout de deux minutes et abandonne la partie.

Le transport HTTP est **WinHTTP**, qui fait partie de Windows : aucune bibliothèque à
installer, et les réglages de proxy du système sont respectés — ce qui compte en entreprise.
C'est la raison de ne pas avoir pris libcurl. Même logique pour l'analyseur JSON, écrit sur
place dans `core/net/json.cpp` plutôt qu'emprunté : le projet n'a aucune dépendance externe sur
aucune de ses plateformes, et lire quelques centaines d'octets de réponse ne justifiait pas de
casser cette propriété.

### Mesurer la force, au lieu de l'estimer

Les ~2600 Elo du moteur viennent d'un **tuning**, pas d'un match. `uci/` corrige cela :
l'adaptateur UCI branche le moteur sur Arena, Cute Chess ou Banksia, et `uci/match.py` fait
jouer deux moteurs l'un contre l'autre et rend un écart d'Elo **avec sa marge**.

C'est aussi le seul moyen honnête de juger un changement d'évaluation. Un tuning qui réduit
l'erreur quadratique sur les positions d'entraînement peut très bien jouer moins bien.

L'adaptateur ne contient aucune règle d'échecs : tout vient de `core/`. Il a cependant forcé
l'ajout de `Board::toFEN()`, qui sert désormais de filet partout ailleurs — une position se
compare en une ligne au lieu de confronter des bitboards — avec son aller-retour vérifié par
`core/tests/test_fen.cpp`.

Deux choses valent d'être retenues de ce chantier.

Le banc d'essai du protocole (`uci/test_uci.py`) utilise **python-chess**, c'est-à-dire une
implémentation d'UCI écrite par quelqu'un d'autre, celle qui fait tourner les bots de Lichess.
Un banc d'essai parlant UCI avec mes propres conventions n'aurait confirmé que ma cohérence
avec moi-même.

Et l'outil de match a été **validé avant d'être cru**, ce qui a révélé un défaut qui rendait
ses chiffres sans valeur : il donnait une seule limite de temps pour les deux moteurs, si bien
qu'un handicap « A a six fois plus de temps » n'existait pas. Il annonçait alors −53 ± 74 Elo,
du bruit pur. Corrigé, et étalonné sur un avantage connu — profondeur 8 contre 4 — il rend
+417 ± 152 Elo, 25 victoires, 5 nulles, aucune défaite — et, sur les deux autres chemins,
+301 ± 137 avec six fois plus de temps par coup, +112 ± 87 avec dix fois plus de temps à la
pendule. La leçon vaut pour tout instrument de
mesure : lui donner un écart connu et vérifier qu'il le retrouve, avant de lui faire dire quoi
que ce soit.

---

### La virgule décimale, ou pourquoi les bancs d'essai tournent en français

Le défaut le plus coûteux du projet tient en un appel de bibliothèque. L'analyseur JSON lisait
les nombres avec `std::strtod`, qui dépend de `LC_NUMERIC`. En français, le séparateur décimal
est la **virgule**. Sur `"game_id":62,` la glibc lit 62, prend la virgule qui suit pour un
séparateur décimal, la **consomme**, et ne revient pas en arrière. L'analyseur reprenait donc
après la virgule, trouvait un guillemet là où il attendait une virgule, et rejetait **l'objet
entier** — en rendant une valeur nulle, indiscernable d'une panne serveur.

Trois raisons pour lesquelles il a fallu si longtemps pour le voir.

Un programme C++ démarre en locale « C » et n'est pas touché. Mais **Qt appelle
`setlocale(LC_ALL, "")`** en construisant `QApplication`. Le défaut ne touchait donc que la
version Linux, sur une machine francophone : Windows et Android étaient indemnes, et le même
`core/net/json.cpp` y fonctionnait.

Il ne frappait que les réponses portant **un nombre suivi d'une virgule**. `"game_id":null,`
passait, `{"challenge_id":64}` passait — le nombre y est suivi d'une accolade. Seul
`"game_id":62,` cassait. D'où le symptôme : le lobby s'affichait, le défi partait, le serveur
créait la partie, et le client restait figé sur le lobby parce que le seul sondage qui
l'annonçait était le seul qu'il ne savait pas lire.

Et **tous les bancs d'essai tournaient en locale « C »**. Ils ne pouvaient pas le voir.

La correction remplace `strtod` par un lecteur de nombres écrit à la main
(`lireNombreJson()`), qui suit la grammaire JSON — un seul point décimal, en toutes langues.
Il est plus juste en prime : `strtod` acceptait `inf`, `nan`, `0x1f` et `+1`, qui ne sont pas
du JSON. Les entiers passent par de l'arithmétique entière, donc exacts.

Et la leçon est devenue une règle : `core/tests/locale_fr.sh` génère une locale à virgule
décimale avec `localedef` si la machine ne l'a pas, et `run.sh`, `run_reseau_reel.sh` et
`test_bot.sh` exécutent les binaires sous cette locale. `test_json.cpp` passe toute sa série
**deux fois**, en « C » et en français, et dit bruyamment si la locale manque — un test
silencieusement sauté est pire qu'un test absent.

---

### Lire une réponse HTTP : une seule fois, pour tout le monde

Chaque plateforme apporte son propre moyen de **lire des octets** — WinHTTP, `QSslSocket`, des
sockets POSIX, `HttpURLConnection` — mais l'interprétation de ces octets est la même partout.
Elle était pourtant écrite quatre fois, et trois copies étaient fausses de la même façon :
elles prenaient « tout ce qui suit les en-têtes » comme corps, sans regarder `Content-Length`
ni `Transfer-Encoding: chunked`.

Contre `php -S`, qui annonce toujours une longueur et n'émet jamais de blocs, c'était juste.
Contre l'Apache du serveur, qui passe en blocs dès qu'il ne connaît pas la longueur à l'avance,
le bot recevait du JSON entrecoupé de tailles hexadécimales. Il le signalait par « coup
refusé » — son message **par défaut**, celui qu'il émet quand la réponse n'a pas de clé
`error`, c'est-à-dire quand elle ne s'analyse pas. Le défaut a vécu des semaines, invisible,
et le journal du serveur en portait la trace : une réponse à un défi refusée puis acceptée
deux secondes plus tard, un coup refusé puis le suivant accepté.

Le plus instructif : `core/tests/http_sockets.cpp`, le transport du banc d'essai, **partageait
l'erreur du code qu'il testait**. Un test ne peut pas révéler un défaut qu'il reproduit.

L'interprétation vit maintenant dans `core/net/http_reponse.h`, en fonctions pures — des
octets en entrée, un code et un corps en sortie — et les quatre transports s'y branchent. Elle
est testée sur les en-têtes **réels** d'Apache, relevés dans une trace de production :
`Content-Length`, blocs simples et multiples, `Transfer-Encoding: gzip, chunked` (où `chunked`
n'est que le dernier élément d'une liste), les deux en-têtes présents à la fois, la casse
mélangée, les lectures partielles.

`core/net/` ne contient aucun appel système : le transport est une interface abstraite, que
chaque plateforme implémente à sa façon — WinHTTP sous Windows (`windows/src/http_win.cpp`),
`QSslSocket` sous Linux (`linux/src/http_qt.cpp`), `HttpURLConnection` de Kotlin appelé par JNI
sous Android (`android/.../jni_online.cpp`). C'est la prédiction qui s'est vérifiée deux fois :
pour Android comme pour Linux, seul le transport a été à écrire.

Le **fil réseau** lui-même a suivi le même chemin. Il vivait dans `windows/src/reseau.cpp`, où
il créait son transport WinHTTP lui-même. Il est maintenant dans `core/net/reseau.cpp` et reçoit
le transport en paramètre :

```cpp
Reseau(online::Transport& transport, std::string url, std::function<void()> notifier);
```

Le client Windows n'a changé que de trois lignes — l'inclusion, un membre `TransportWinHttp`, et
l'argument supplémentaire à la construction — et le client Linux a hérité sans rien réécrire de
la machine à états, du rythme de sondage, du signe de vie et de l'invalidation par génération.
C'est aussi la seule raison pour laquelle **la version Windows doit être recompilée** après ce
changement : son comportement est identique, mais ses fichiers sources ne sont plus les mêmes.

---

## Les pièces

Les deux applications utilisent les **mêmes glyphes Unicode pleins** (♟♞♝♜♛♚) pour les deux
camps ; seules les couleurs les distinguent. Les glyphes creux (♔♕♖) sont trop fins et
disparaissent sur une case claire. `U+FE0E` force le rendu texte : sans lui, certains systèmes
substituent leur police emoji, d'une taille et d'une couleur imposées.

| | corps | contour | ombre portée |
|---|---|---|---|
| Blanches | `#F8FAFC` | `#1F2937` | noire, 45 % |
| Noires | `#111827` | `#C2C7D0` | blanche, 22 % |

Trois points décident de l'apparence, et chacun a coûté un aller-retour :

- **Chaque camp est l'inverse de l'autre** — clair cerné de sombre, sombre cerné de clair. Un
  contour sombre des deux côtés ne distingue plus rien ; un corps éclairci à la place du
  contour clair donne des pièces grises.
- **`paint-order: stroke fill`** : le contour se trace **avant** le remplissage, qui en
  recouvre la moitié interne. Un trait de 1 px ne laisse donc que 0,5 px sur la case. Le
  tracer en second doublerait cette épaisseur et ramènerait un halo trop marqué.
- **La taille est une taille em** (0,72 × la case), comme un `font-size` — et non la boîte
  englobante du glyphe, qui donnait des pièces nettement plus grandes.

Ces couleurs sont **dupliquées** entre `desktop/ui/AppCore.cpp` (`App::drawPiece`, pour Windows
et Linux) et `android/.../ChessBoard.kt` : chacun les exprime dans le type de sa plateforme, et
aucun n'est utilisable par l'autre. C'est la seule duplication consciente du projet : si tu en
changes une, change-la aux deux endroits. Le tracé lui-même (ombre, contour sous le
remplissage, taille em) est la primitive `Canvas::chessPiece`, réalisée en Direct2D et en QPainter.

---

## Langue

L'interface suit celle du système : français, anglais, allemand, italien, espagnol. Windows
parcourt la liste **ordonnée** des langues préférées (`GetUserPreferredUILanguages`), et Linux
la variable `LANGUAGE` puis `LC_ALL`, `LC_MESSAGES` et `LANG` dans l'ordre de gettext
(`linux/src/langue_posix.h`) — `QLocale::system()` ne rend qu'une locale et ignore `LANGUAGE`,
ce qui aurait affiché deux langues différentes au même utilisateur selon le système. Plutôt que
la seule langue de l'interface — ce qui compte en Suisse, où un Windows en allemand chez
quelqu'un ayant mis le français en tête affichera le français. Android lit
`Locale.getDefault()`.

La **notation algébrique suit la langue**, parce qu'elle est nationale :

| | cavalier | fou | tour | dame | roi |
|---|---|---|---|---|---|
| Français | C | F | T | D | R |
| Anglais | N | B | R | Q | K |
| Allemand | S | L | T | D | K |
| Italien | C | A | T | D | R |
| Espagnol | C | A | T | D | R |

Le même coup s'écrit donc `Cf3`, `Nf3` ou `Sf3`. C'est la partie de l'interface qu'un joueur
étranger lit le plus.

La langue se choisit aussi dans les **Paramètres** des versions de bureau (« Système » ou l'une
des cinq). Les textes de l'interface de bureau sont dans `desktop/ui/Lang.cpp`, une table dont
la clé est le texte français ; la notation, elle, vient toujours de `core/game/langue.cpp`.

Android et le web ont, comme la version de bureau, leurs Paramètres « Langue » (Système ou
l'une des cinq) et leur table de textes : `android/.../Strings.kt` et la table `TEXTS` de
`web/index.html`, aux mêmes libellés que `desktop/ui/Lang.cpp`. La notation d'Android vient de
`core/game/langue.cpp` à travers JNI ; celle du web utilise les mêmes lettres. Les textes du
bot restent dans `core/game/langue.cpp`. Seul le nom affiché sous l'icône Android reste une
ressource (`res/values-xx/strings.xml`) : le système le lit avant que le code tourne.

Ajouter une langue : une colonne dans la table, une ligne dans `langueDuSysteme()`, une entrée
dans `enum class Langue` côté Kotlin. Les chaînes de format (`%d`, `%llu`, `%.1f`) doivent
garder leurs marqueurs dans le même ordre d'une langue à l'autre.

Pour vérifier une traduction sans changer la langue du système : Paramètres → Langue de
l'interface, ou sous Linux `LANGUAGE=de ./build/echecs`.

---

## La seule modification apportée au moteur pour le porter

`core/engine/bitboard.h` — les trois opérations de comptage de bits. GCC et Clang les exposent
via `__builtin_ctzll` / `__builtin_clzll` / `__builtin_popcountll`, que MSVC ne connaît pas :

```cpp
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
inline int bitScanForward(Bitboard b) { unsigned long i; _BitScanForward64(&i, b); return (int)i; }
/* ... */
#else
  /* version GCC/Clang inchangée */
#endif
```

Le NDK Android étant un Clang, il prend la même branche que le serveur Linux. Tout le reste du
moteur — bitboards magiques, négamax alpha-bêta, table de transposition, quiescence, null-move,
LMR, RFP, SEE — est du C++17 standard.

---

## Le jeu en ligne sur Android

Les trois versions parlent le même protocole : `core/net/online.cpp` est compilé par Visual
Studio, par le NDK et dans le bot. Rien n'en est réécrit.

**Le transport HTTP est en Kotlin**, et c'est le seul choix de conception notable.
`online::Transport` est abstrait, et chaque plateforme l'implémente avec ce qu'elle a. Côté
Android, l'écrire en C++ aurait obligé à embarquer de quoi faire du TLS, que le NDK ne fournit
pas. `jni_online.cpp` rappelle donc Kotlin — `OnlineTransport.poster()` — et Android s'occupe
du chiffrement, des proxys et de la permission réseau.

**Deux mutex distincts.** Le pont solo sérialise ses appels derrière un verrou que la recherche
détient jusqu'à cinq secondes. Le partager ferait attendre un sondage réseau derrière une
évaluation, et la partie paraîtrait figée. Le client en ligne a donc le sien, et les deux ne se
croisent jamais.

**Le coup s'affiche avant la réponse du serveur.** `nativeOnlinePreview()` applique le coup à
la position puis le défait, et rend la position qui en résulte ; le damier la montre
immédiatement. Sans cela, on ne voyait sa propre pièce bouger qu'au rafraîchissement suivant —
souvent en même temps que la réponse de l'adversaire, qui avait eu le temps de jouer.
L'état du serveur reprend la main dès qu'il arrive : c'est lui l'arbitre, et il corrigerait
l'affichage si le coup était refusé. `android/jnitest/run_online.sh` vérifie à chaque coup que
l'aperçu coïncide avec la position que le serveur renvoie, case pour case.

**L'écran de jeu est réutilisé tel quel.** La partie en ligne s'affiche dans le même écran que
la partie solo (`EcranJeu`, dans `Screens.kt`) : `ChessBoard` reçoit une `VueDamier` fabriquée à
partir de l'état réseau ; thèmes, coordonnées, surlignage, analyse et pièces sont écrits une fois.

> **`api.php` à redéployer** : `SESSION_TIMEOUT` passe de 2 à **10 minutes**. Deux minutes
> suffisaient tant que les clients étaient des ordinateurs ; un téléphone suspend ses
> coroutines dès que l'écran se verrouille, et regarder un message pendant une partie la
> faisait déclarer abandonnée.

## Rester inscrit au salon en jouant en solo

Une fois connecté au salon du jeu en ligne, le bouton **Jouer en solo en attendant** (ou Échap)
referme la fenêtre du salon *sans se déconnecter* : vous jouez contre l'ordinateur et restez
visible des autres joueurs (« Salon en ligne : pseudo » dans la barre d'état). Si quelqu'un vous
défie, une boîte **Défi reçu** propose **Accepter** (la partie solo est abandonnée, la partie en
ligne commence) ou **Refuser** (la partie solo continue ; fermer la boîte vaut refus). La boîte
se referme seule si le défi est annulé. En mode mini, la fenêtre normale revient pour l'afficher.
**Jouer en ligne** rouvre le salon ; **Se déconnecter** le quitte vraiment.

La description ci-dessus est celle de Windows et Linux. Même principe ailleurs :

- **Web** : boutons **Jouer en solo en attendant** et **Quitter le salon** sous l'échiquier du
  salon. En solo, une ligne « Inscrit au salon : pseudo » rappelle l'inscription, avec les liens
  *Voir le salon* et *Quitter le salon* ; le salon est sondé toutes les 2 secondes.
- **Android** : mêmes deux boutons au bas du salon. En solo, le globe de la barre du haut passe
  en couleur d'accent ; il rouvre le salon. La partie contre l'ordinateur n'est pas perdue quand
  on accepte un défi : on la retrouve en revenant du jeu en ligne.

## Mode mini (Windows et Linux)

Menu **Affichage → Mode mini (échiquier seul)** ou **Ctrl+M** : la fenêtre se réduit à
l'échiquier sous une fine barre et reste au premier plan, comme une incrustation vidéo. Elle
se place en bas à droite de l'écran la première fois, puis là où on l'a laissée (pour la
session) ; on la déplace par sa barre et on la redimensionne par ses bords.

- La barre montre l'état de la partie (« À vous de jouer », « Au tour de … », échec, indice),
  un bouton pour revenir à la fenêtre normale (ou Ctrl+M, ou double-clic sur la barre) et la
  fermeture.
- On joue normalement, contre l'ordinateur comme en ligne : sélection, meilleur coup en bleu,
  choix de la promotion, raccourcis clavier (Ctrl+Z, Ctrl+I…).
- **Fin de partie** (mat, nulle, abandon de l'adversaire) : le résultat s'affiche dans la barre
  et on reste en mode mini ; la boîte de résultat attend le retour à la fenêtre normale.
- Pour les autres boîtes de dialogue (défi reçu, confirmation), la fenêtre normale revient
  d'elle-même.

Côté code : `App::toggleMini()` et la branche `mini_` de `computeLayout()` dans
`desktop/ui/AppCore.cpp` ; `Host::setMiniMode()` applique taille, position et premier plan
(`windows/src/WinMain.cpp`, `linux/src/QtMain.cpp`). La géométrie enregistrée à la fermeture
est toujours celle de la fenêtre normale.

## Finales élémentaires

Le moteur n'a pas de tables de finales (contrairement aux Dames) : il s'appuie sur la recherche,
complétée dans `core/engine/eval.cpp` par des connaissances propres aux finales les plus simples.

- **« Mop-up »** : quand un camp n'a plus de pions ni plus d'une pièce mineure face à une
  avance décisive, le roi adverse poussé vers le bord et le rapprochement des rois sont
  récompensés ; avec fou + cavalier, le roi adverse est conduit vers un coin de la couleur du
  fou, le seul où le mat existe.
- **Roi + pion contre roi** : verdict exact (gain ou nulle), calculé une fois au premier usage
  par analyse rétrograde (≈ 30 ms, sans fichier).

Deux défauts de la recherche (`search.cpp`) empêchaient aussi de conclure : les scores de mat
étaient stockés dans la table de transposition sans tenir compte de la distance à la racine
(un « mat en 7 » restait « mat en 7 » coup après coup), et la recherche s'arrêtait dès qu'un
score de mat apparaissait, même relu de la table à la profondeur 1. Résultat, auparavant :
roi + dame contre roi finissait en **nulle par répétition**. Mesures (moteur contre lui-même,
roi adverse au centre au départ) :

| Finale | 0,3 s par coup, avant | 0,3 s par coup, après |
|---|---|---|
| Roi + dame contre roi | nulle (répétition) | mat en 8 coups |
| Roi + tour contre roi | nulle (répétition) | mat en 16 coups |
| Roi + pion contre roi (gagnant) | nulle (répétition) | promotion puis mat en 19 coups |
| Roi + fou + cavalier contre roi | pas de mat | mat en 36 coups à 1 s par coup (43 à 3 s) |

`core/tests/test_finales.cpp` vérifie ces points à chaque passage de `core/tests/run.sh`.
Le niveau Avancé réfléchit environ 3 s par coup (jusqu'à 10 s dans les positions critiques) : il conclut donc ces finales sans difficulté.

## Recherche : PVS, réductions et répétitions (novembre 2026)

Le moteur n'atteignait que la profondeur 11-12 en 3 s pour ~4,5 millions de positions : il
explorait environ 4 coups par position. Trois changements dans `core/engine/search.cpp` :

- **Recherche à variation principale (PVS)**, à la racine et dans l'arbre : le premier coup est
  cherché en fenêtre complète, les suivants en fenêtre nulle, et recherchés à nouveau seulement
  s'ils font mieux. Auparavant tous les coups étaient cherchés en fenêtre complète.
- **Réductions des coups tardifs** selon la profondeur ET le rang du coup
  (`0,75 + ln(profondeur) × ln(rang) / 2,25`), corrigées par l'historique (les coups calmes
  essayés sans succès avant une coupure sont désormais pénalisés) et les killers ; **coup nul**
  tenté seulement si l'évaluation statique atteint bêta, avec une réduction qui croît avec la
  profondeur et l'avance.
- **Répétitions** : on ne remonte que jusqu'au dernier coup irréversible, et une position déjà
  rencontrée dans le chemin exploré est nulle dès la première répétition.

Mesures contre la version précédente (`uci/match.py`, 320 parties, 160 ouvertures jouées des
deux côtés) :

| Condition | Victoires / nulles / défaites | Écart |
|---|---|---|
| 0,1 s par coup | 112 / 150 / 58 | **+59 Elo ± 27** |
| profondeur fixe 8 | 48 / 202 / 70 | −24 Elo ± 23 |

À temps égal le moteur est plus fort ; à profondeur égale il est un peu plus faible, puisqu'il
réduit davantage (41 % de positions en moins à la profondeur 11). Le niveau Moyen, plafonné à
la profondeur 8, perd donc peut-être une vingtaine de points : négligeable devant son tirage
volontaire de coups moins bons, mais à remesurer si l'on recalibre les niveaux.

## Vitesse de la recherche (novembre 2026)

Le profil montrait que l'évaluation prenait plus de 40 % du temps, et que chaque position
allouait de la mémoire et jouait puis reprenait tous ses coups pour en vérifier la légalité.

- **Cache d'évaluation** (`eval.cpp`) : le résultat est mémorisé par clé de hachage (1 Mo).
  Strictement le même score qu'un recalcul. Après toute modification de `EVAL`, appeler
  `viderCacheEvaluation()` (`resetEvalParamsToDefault()` le fait).
- **Coups pseudo-légaux** dans la recherche et la quiescence : la légalité est vérifiée au
  moment de jouer le coup. Après une coupure au premier coup, les autres ne sont jamais joués.
- **Tampons de coups par niveau de l'arbre** : plus aucune allocation pendant la recherche ;
  dans la quiescence, la SEE n'est calculée qu'une fois par capture.
- **Extension d'échec** : on regarde les pièces qui attaquent la case au lieu de générer tous
  les coups légaux de l'adversaire à chaque échec.

Profondeur 11 sur quatre positions : 3 103 ms → 1 772 ms. Match contre la version précédente
(320 parties, 0,1 s par coup) : 123 / 133 / 64, soit **+65 Elo ± 28**.

**Essayé puis écarté**, mesuré dans les mêmes conditions : lire et écrire la table de
transposition dans la quiescence (96 / 121 / 103, −8 Elo ± 31), et y chercher en plus toutes
les parades quand le roi est en échec (107 / 107 / 106, 0 ± 32). Aucun gain : non retenu.

## Android et web : le format de la version Dames

Les deux versions mobiles reprennent la présentation et les fonctions de l'application Dames,
et celles des versions de bureau :

- **cartes des joueurs** (couleur, pièces prises, avance matérielle, camp au trait en évidence),
  ligne d'état, échiquier, **carte d'évaluation** (verdict, barre, « Prof. N · meilleur coup »,
  temps et positions), trois boutons d'action — sans liste des coups, pour garder l'écran dégagé ;
- **analyse continue pendant votre tour** à pleine force (30 s sur mobile, 60 s sur ordinateur
  pour le web), arrêtée dès qu'un coup est joué ou que l'application passe en arrière-plan ;
- **même code couleur partout** : vert pour la pièce choisie et ses coups (point, anneau pour une
  prise), bleu pour le meilleur coup ou l'indice (case de départ teintée et cerclée, arrivée en
  point ou en anneau) — toucher l'arrivée bleue joue le coup ; jaune le dernier coup, rouge
  l'échec ; choisir une pièce masque le coup bleu jusqu'au coup suivant ;
- **Indice**, **changer de couleur** et **nouvelle partie** avec confirmation si une partie est en
  cours, annulation ;
- **Paramètres** : clair/sombre/système, couleur de l'échiquier (Vert, Bois, Bleu, Gris, Brun,
  comme sur le bureau), évaluation, meilleur coup, coordonnées, promotion automatique en dame,
  niveau, langue ;
- **jeu en ligne** dans le même écran que la partie solo, avec analyse et indice, « Réclamer la
  nulle » quand le serveur l'autorise, abandon confirmé, boîte de résultat ; les coups joués
  sont retrouvés à partir des positions du serveur (`deduireCoups`, comme sur le bureau), d'où
  la notation et le dernier coup surligné.

**Android** : l'analyse passe par `ChessEngine.analyser()` (`nativeAnalyse` dans
`jni_bridge.cpp`). Elle travaille sur une **copie** de la position et ne garde pas le verrou de
la partie : jouer, annuler et redessiner restent possibles pendant qu'elle tourne. Un second
verrou (`g_recherche`) garantit qu'une seule recherche utilise le moteur à la fois, et chaque
analyse a son propre drapeau d'arrêt (`nativeCancelAnalyses`), qu'aucune recherche suivante ne
peut effacer. Comme sur le bureau, la table de transposition est vidée avant un coup de
l'ordinateur si l'analyse a tourné, pour que les niveaux faibles n'en profitent pas.
`android/jnitest/run.sh` vérifie ces points sans Android (rapports par profondeur, mat en 1
noté « Ta8# » puis « Ra8# », annulation en moins d'une demi-seconde, coup joué pendant une
analyse) ; `run_online.sh` vérifie la reconstruction des coups en ligne contre le bot.
L'icône est celle de Windows et Linux : `android/icone/generer_icone_android.py` la régénère.

Le code Kotlin n'a pas pu être compilé ici faute de SDK Android (il a été vérifié contre des
déclarations minimales des API Compose) : un premier passage dans Android Studio reste à faire.
Un point à vérifier au premier lancement : l'affichage des glyphes d'échecs dépend des polices
de l'appareil. Si des pièces manquaient, embarquer *Noto Sans Symbols 2* dans
`app/src/main/res/font/` et la désigner dans `ChessBoard.dessinerPiece`.

## Android TV / Google TV (Chromecast)

La même application s'installe sur un Chromecast avec Google TV ou un autre boîtier Android TV :

- **architectures** : l'APK contient aussi le moteur en 32 bits (`armeabi-v7a`). Le Chromecast
  avec Google TV n'a qu'un système 32 bits et refusait l'APK comme « incompatible ». Un
  téléphone récent continue de prendre la version 64 bits ;
- **manifeste** : écran tactile non obligatoire, catégorie `LEANBACK_LAUNCHER` (l'application
  apparaît dans l'accueil Google TV) et bannière 320 × 180 (`drawable-xhdpi/banniere_tv.png`,
  générée par `android/icone/generer_icone_android.py`) ;
- **télécommande** : quand l'échiquier a le focus, un **curseur orange** se déplace aux
  flèches ; OK touche la case sous le curseur, exactement comme un doigt (choisir la pièce,
  puis la case d'arrivée, ou l'arrivée bleue du meilleur coup). Au bord de l'échiquier, la
  flèche fait passer le focus aux boutons voisins. Retour repose la pièce choisie. Chaque
  bouton, interrupteur et choix des Paramètres montre un anneau bleu quand il a le focus ;
- **sur une TV seulement** (`Tv.kt`, détection par `UiModeManager`) : textes 20 % plus grands,
  marge autour de l'écran (téléviseurs qui rognent les bords), et l'échiquier reprend le focus
  à chaque nouvelle position pour qu'on rejoue aussitôt.

Sur un téléphone en usage tactile, rien ne prend le focus : ni curseur ni anneau ne s'affichent.
Avec un clavier branché, les flèches y fonctionnent aussi. À tester dans l'émulateur
« Television » d'Android Studio ou directement sur le boîtier.

## La version web

`web/index.html` est une page autonome. Le moteur C++ est compilé en WebAssembly
(`web/build_wasm.sh`, qui compile `core/engine`, `core/game` et `web/wasm/WasmApi.cpp`) et
tourne dans un **Web Worker** (`chess_worker.js`) : la page ne se fige jamais, ni pendant la
réflexion de l'ordinateur ni pendant l'analyse. Les niveaux sont ceux des autres versions
(`choisirCoupMoteur`). Une recherche ne s'interrompant pas de l'intérieur, la page termine le
worker et en relance un quand elle n'a plus besoin d'un résultat. Après une recompilation,
changer `ENGINE_VERSION` dans `index.html` pour contourner le cache des navigateurs.

Les règles du déplacement des pièces restent en JavaScript dans la page (génération des coups,
roque, prise en passant, notation algébrique avec lettres nationales, nulles automatiques) : il
faut les connaître à chaque toucher, sans aller-retour vers le worker. Elles sont vérifiées par
`perft` contre les positions de référence (départ, « Kiwipete », positions 3 et 4). Sans les
fichiers WASM (ou ouverte en `file://`), la page retombe sur une petite IA JavaScript, plus
faible et sans évaluation.

L'échiquier est stocké dans le sens réel (rangée 0 = 8e rangée), comme sur le serveur ; seul
l'affichage se retourne quand on a les Noirs. Le serveur ne transmettant que la position, le
coup joué en ligne est retrouvé parmi les coups légaux qui y mènent.

Fichiers à déployer : `index.html`, `chess_worker.js`, `chess_engine.js`, `chess_engine.wasm`,
`api.php`, `manifest.webmanifest`, `sw.js` et le dossier `icones/`.

**Version installable (PWA).** La page s'installe comme une application : Android « Installer
l'application », iPhone/iPad Partager → « Sur l'écran d'accueil », ordinateur (Chrome, Edge)
icône d'installation dans la barre d'adresse. Elle s'ouvre alors en plein écran, avec son icône,
et le jeu contre l'ordinateur marche **hors ligne** (moteur WASM mis en cache par `sw.js`).
Le jeu en ligne demande évidemment le réseau ; `api.php` n'est jamais mis en cache. Il faut un
serveur en HTTPS. Fichiers : `manifest.webmanifest`, `sw.js`, `icones/` (régénérées par
`icones/generer_icones_web.py`, mêmes icônes que Windows, Linux et Android). Après une mise à
jour des fichiers, augmenter `VERSION` dans `sw.js`.


## Remerciements et inspirations

Le moteur est écrit de zéro, mais il doit beaucoup au travail public d'autres projets :

- **Stockfish** (https://stockfishchess.org) : la recherche (`core/engine/recherche.inc`) reprend
  ses IDÉES, nommées dans les commentaires : tri des coups par étapes, historiques « à gravité »
  et de continuation, LMR continue, extensions singulières doubles et négatives, vérification du
  coup nul, correction de l'évaluation, ajustement de profondeur a posteriori, vote des fils, etc.
  Aucune ligne de son code n'est reprise ; les structures, les formules et les réglages (SPSA)
  sont les nôtres.
- **bullet** (https://github.com/jw1912/bullet) : entraînement des réseaux NNUE (`nnue/entrainement`)
  et format `quantised.bin` lu par le moteur.
- **Leela Chess Zero** (https://lczero.org) et le projet Stockfish, qui publie ces données : une
  partie des positions d'entraînement (binpacks notés par Leela, corrigés à notre échelle, voir
  `nnue/README.md`).
- **Fathom** (`core/engine/fathom`, licence MIT) : lecture des tables de finales Syzygy.
- **Strategic Test Suite** (`nnue/suites/sts.epd`, licence dans `LICENCE_STS.txt`) : positions de
  diagnostic de la recherche.
- **fastchess** : matchs et SPRT de `nnue/tester.sh`, SPSA de `nnue/spsa.py` (méthode d'OpenBench).
