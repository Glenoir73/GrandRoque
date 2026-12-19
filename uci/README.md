# Adaptateur UCI

Le moteur, parlant le protocole que comprennent les interfaces d'échecs. Un seul binaire, sans
dépendance.

```bash
uci/build.sh                  # produit uci/echecs-uci
uci/build.sh /usr/local/bin/echecs-uci
```

## Version publique

```bash
uci/publier.sh                # dist/GrandRoque-<version>.zip : Linux et Windows, AVX2 et SSE4.2
```

Exécutables statiques, réseau intégré ; notes de version en anglais tirées de
`uci/LISEZMOI_PUBLICATION.txt`. Le numéro de version est `VERSION` dans `main.cpp`, le même que
`ENGINE_VERSION` de la version web. Les exécutables Windows se compilent avec MinGW-w64
(`uci/build_windows.sh`) et sont à essayer sur un vrai Windows avant de les publier.

Options UCI pour les utilisateurs : `Hash` (jusqu'à 64 Go), `Threads`, `Move Overhead` (marge de
temps par coup, 30 ms), `SyzygyPath`, `SyzygyProbeLimit`, `EvalFile`, `UCI_Chess960`. Les
autres servent aux réglages (SPSA).

Chess960 : avec `UCI_Chess960 true`, les roques s'écrivent « le roi prend sa tour » (e1h1), à
l'entrée comme à la sortie ; une FEN dont les tours de roque ne sont pas en a/h passe d'elle-même
en 960. Droits de roque lus en KQkq, Shredder-FEN (HAha) ou X-FEN. Vérifié par
`core/tests/test_960.cpp` et `test_960.py` (comparaison à python-chess), dans `core/tests/run.sh`.

## À quoi ça sert

Avec UCI, le moteur se branche sur Arena, Cute Chess, Banksia ou fastchess et joue contre
d'autres moteurs : on obtient un Elo **mesuré**, avec sa barre d'erreur. Les outils de mesure
actuels sont dans `nnue/` (`tester.sh`, `spsa.py`, `match_ccrl.sh`, voir `nnue/README.md`) ;
`match.py` ci-dessous est l'outil d'origine, plus simple.

## Mesurer

### D'abord python-chess

C'est la seule dépendance de `match.py` et de `test_uci.py`. Il n'y a **pas** de paquet
`python3-chess` chez Debian ni Ubuntu — le seul nom proche, `pychess`, est un client graphique
sans rapport.

```bash
sudo apt install python3-venv            # si absent
python3 -m venv ~/.venv-echecs
~/.venv-echecs/bin/pip install chess
```

Les deux scripts se lancent alors avec le Python de cet environnement. Pour s'épargner le
chemin complet à chaque fois :

```bash
alias pyechecs=~/.venv-echecs/bin/python
pyechecs uci/match.py --a ... --b ...
```

### Mesurer

```bash
# Deux versions du moteur l'une contre l'autre, pour juger d'un changement de tuning.
pyechecs uci/match.py --a ./echecs-uci-nouveau --b ./echecs-uci-ancien --parties 200 --temps 0.3

# Contre une référence calibrée. Stockfish non bridé gagnerait 100 à 0 : on le ramène
# au niveau qu'on veut mesurer.
sudo apt install stockfish
pyechecs uci/match.py --a ./echecs-uci --b /usr/games/stockfish --parties 100 --temps 2 \
    --option-b UCI_LimitStrength=true --option-b UCI_Elo=2600
```

### La cadence : temps fixe ou pendule

`--temps 2` donne deux secondes **par coup** (`go movetime`). Ce n'est pas une cadence : le
moteur ne peut pas réfléchir plus longtemps dans une position critique et moins dans une
position forcée. Trois conséquences, dont deux faussent la mesure.

- La **gestion du temps** du moteur n'est jamais exercée. C'est pourtant du code qui peut être
  faux, et dont la faute se paie par une perte au temps.
- Les **listes publiées** jouent à la pendule. Un chiffre obtenu à temps fixe ne leur est pas
  comparable.
- Le `UCI_Elo` de Stockfish est **calibré à 120 s + 1 s**, donc à la pendule.

D'où `--cadence` :

```bash
pyechecs uci/match.py --a ./echecs-uci --b /usr/games/stockfish --cadence 120+1 \
    --parties 20 --option-b UCI_LimitStrength=true --option-b UCI_Elo=2600
```

Une perte au temps est appliquée comme en tournoi, et **signalée** dans le bilan : répétée,
elle désigne un défaut de gestion du temps et non une faiblesse de jeu.

`--cadence-b` permet un handicap de pendule, ce qui sert à valider ce mode comme la profondeur
valide l'autre : dix fois plus de temps pour A, 20 s + 0,2 s contre 2 s + 0,02 s, donne
**+112 ± 87 Elo** sur 16 parties — 5 victoires, 11 nulles, aucune défaite, aucune perte au
temps.

### Combien vaut le temps, mesuré

| handicap | cadence | écart mesuré |
|---|---|---|
| profondeur 8 contre 4 | — | +417 ± 152 |
| 6× le temps | 0,3 s contre 0,05 s par coup | +301 ± 137 |
| 10× le temps | pendule 20+0,2 contre 2+0,02 | +112 ± 87 |

Le temps rapporte beaucoup moins quand on en a déjà, et le taux de nulles grimpe avec la
cadence — 30 % en rapide, 69 % à 20 s + 0,2 s. Conséquence pratique : **mesurer à cadence
longue demande plus de parties**, puisque les nulles compriment le signal.

### Quelle cadence pour estimer l'Elo

Il n'y en a pas d'universelle, cela dépend de ce qu'on mesure.

Pour un chiffre **relatif** — « ce changement de tuning améliore-t-il le jeu ? » — rapide est
l'usage, parce qu'il faut beaucoup de parties. Les développeurs de Stockfish testent à
10 s + 0,1 s et 60 s + 0,6 s.

Pour un chiffre **absolu**, il faut reproduire les conditions de la référence. Contre un
Stockfish bridé, c'est donc `--cadence 120+1`. Et l'échelle obtenue n'est pas celle de la
FIDE : l'ancrage de `UCI_Elo` est **CCRL 40/4**.

Compromis raisonnable : repérer le niveau où l'on croise 50 % avec une pendule rapide
(`--cadence 10+0.1`, quelques minutes par match), puis confirmer ce seul niveau à
`--cadence 120+1` avec 100 parties ou plus.

L'outil rend un écart d'Elo **avec sa marge**, et refuse de conclure quand l'écart est plus
petit qu'elle. C'est le point important : « +12 Elo » sur quarante parties ne veut rien dire.

Trois précautions sont intégrées, parce que sans elles le chiffre est faux :

- **Les couleurs alternent**, et chaque ouverture est jouée deux fois, une par camp. Les Blancs
  ont un avantage réel ; sinon on mesure surtout qui les a eus.
- **Les ouvertures varient.** Deux moteurs déterministes partant de la position initiale
  rejouent la même partie indéfiniment : le résultat serait 100 % ou 0 % et ne dirait rien.
- **`ucinewgame` est envoyé à chaque partie**, ce qui vide la table de transposition. Sans cela
  une partie hérite du cache de la précédente, les parties ne sont plus indépendantes, et la
  marge d'erreur — qui suppose justement qu'elles le sont — devient fausse.

Une option UCI inconnue fait **échouer** l'outil au lieu d'être ignorée. Un moteur UCI ignore
silencieusement ce qu'il ne connaît pas : sans ce contrôle, écrire `UCI_ELO` au lieu de
`UCI_Elo` donnerait un adversaire à pleine force et un écart d'Elo faux, sans un mot
d'avertissement.

### Le défaut que la validation a attrapé

La première version de `match.py` donnait **une seule** limite à `jouer_partie()`, appliquée aux
deux moteurs. Un handicap « A a six fois plus de temps que B » donnait donc en réalité les six
secondes aux **deux** quand A avait les Blancs, et la cadence rapide aux **deux** quand A avait
les Noirs. Le handicap n'existait pas, et l'outil annonçait tranquillement un écart calculé sur
du bruit : 42,5 % pour A, −53 ± 74 Elo.

Ce qui l'a révélé, c'est d'avoir validé l'outil avant de s'en servir : donner un avantage
**connu** et vérifier qu'on le retrouve. Avec un handicap en profondeur, 8 contre 4, l'outil
corrigé rend 91,7 % et +417 ± 152 Elo — 25 victoires, 5 nulles, aucune défaite. Un handicap en
profondeur est le meilleur étalon : il ne dépend ni de la charge de la machine ni du temps de
démarrage.

```bash
uci/match.py --a ./echecs-uci --b ./echecs-uci --profondeur 8 --profondeur-b 4 --parties 30
```

Le chemin du **temps**, celui qui avait échoué, a été revérifié ensuite : six fois plus de
temps par coup, 0,3 s contre 0,05 s, 20 parties → 85 %, **+301 ± 137 Elo**, 14 victoires,
6 nulles, aucune défaite. Un peu moins que le handicap en profondeur, ce qui est attendu : la
recherche n'utilise qu'environ un tiers du budget annoncé, elle s'arrête quand la profondeur
suivante ne tiendrait pas.

Refaire ces deux vérifications après toute modification de `match.py`.

## Le protocole

```bash
uci/test_uci.py ./echecs-uci
```

Le banc d'essai utilise **python-chess**, c'est-à-dire une implémentation du protocole écrite
par quelqu'un d'autre — celle qui fait tourner les bots de Lichess. Un banc d'essai qui
parlerait UCI avec mes propres conventions confirmerait seulement que je suis cohérent avec
moi-même. python-chess est strict, attend le protocole tel qu'il est spécifié, et se bloque ou
lève une exception dès qu'un moteur s'en écarte.

Trente-et-un contrôles : la poignée de main, un mat en un annoncé `mate 1` et non en
centipions, les lignes `info` dont la profondeur et les nœuds ne reculent jamais, le roque, la
prise en passant, la promotion, une position sans coup légal, les entrées malformées, `go
infinite` suivi de `stop`, et une partie complète du moteur contre lui-même sans
désynchronisation.

### Ce qui est pris en charge

| | |
|---|---|
| `uci`, `isready`, `quit` | la poignée de main |
| `ucinewgame` | vide la table de transposition |
| `position startpos [moves …]` | |
| `position fen <FEN> [moves …]` | |
| `go movetime <ms>` | temps fixe par coup |
| `go wtime <ms> btime <ms> [winc] [binc]` | pendule ; le budget est calculé pour le camp au trait |
| `go depth <n>`, `go infinite` | |
| `go` sans argument | repli sur un budget de 3 s |
| `stop` | rend le meilleur coup trouvé jusque-là |
| `setoption name Hash value <Mio>` | 1 à 1024, défaut 64 |
| `setoption name Threads value <n>` | 1 à 64, défaut 1 (recherche Lazy SMP) |

Ce qui n'est **pas** pris en charge : le pondering, et l'adaptateur ne l'annonce pas — une
interface qui ne voit pas `option name Ponder` ne l'utilise pas. `MultiPV` non plus, la
recherche ne gardant qu'une variante. Et `go nodes <n>` est accepté sans être honoré : le
moteur n'expose pas de borne en nœuds, donc la commande retombe sur le budget par défaut.
Vérifié : ni `go` nu ni `go nodes` ne bloquent, tous deux rendent un `bestmove` — c'est le
point qui compte, une interface qui n'en reçoit pas attend indéfiniment.

### Deux contraintes qui ne sont pas des raffinements

La recherche tourne sur un **fil séparé**. UCI autorise `stop` pendant une recherche, et
`go infinite` ne s'arrête que comme cela : lire l'entrée standard en même temps est donc
obligatoire.

Il faut **exactement un `bestmove` par `go`**, jamais zéro, jamais deux. Une interface qui n'en
reçoit pas attend indéfiniment ; une qui en reçoit deux se désynchronise pour le reste de la
partie. C'est pourquoi l'adaptateur garde un drapeau de recherche en cours et joint toujours le
fil précédent avant d'en lancer un autre — le moteur n'est pas réentrant, son état vivant dans
des variables globales de `search.cpp`.

## Aucune règle d'échecs dans ce dossier

Tout vient de `core/` : la génération de coups, la recherche, la notation UCI, l'analyse d'un
coup, le chargement et l'export FEN. `main.cpp` ne fait que traduire des lignes de texte en
appels, et des résultats en lignes de texte. L'export FEN (`Board::toFEN()`) a été ajouté pour
cet adaptateur et sert désormais de filet ailleurs : une position se compare en une ligne au
lieu de confronter des bitboards. Son aller-retour est vérifié par `core/tests/test_fen.cpp`.
