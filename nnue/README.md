# Réseau NNUE du moteur d'échecs

Objectif : remplacer l'évaluation classique (`core/engine/eval.cpp`) par un petit réseau de
neurones « efficacement mis à jour » (NNUE), entraîné sur des positions notées par Stockfish.

| Étape | Outil | Machine | Durée indicative |
|---|---|---|---|
| 1. Générer les positions | `gen_donnees.py` + Stockfish | processeur (tous les cœurs) | ~0,5 à 1 jour pour 100 M |
| 2. Préparer les données | `preparer_donnees.sh` + `bullet-utils` | processeur | quelques minutes |
| 3. Entraîner | `entrainement/` (bullet) | carte graphique (ROCm) | quelques heures |
| 4. Utiliser dans le moteur | `core/engine/nnue.cpp` | — | — |

Architecture : (768 → 256) × 2 → 1, activation SCReLU, quantification QA = 255, QB = 64,
échelle calibrée sur les données (voir 2 bis). Un réseau pèse environ 400 Ko.

## 1. Générer les positions

Prérequis : Python 3, `pip install chess`, et la dernière version de Stockfish
(stockfishchess.org, version « x86-64-avx512 » pour un Ryzen AI 9 HX 370).

```bash
cd nnue
nohup python3 gen_donnees.py --stockfish /chemin/stockfish --sortie donnees --positions 100000000 > gen.log 2>&1 &
tail -f gen.log          # vitesse et temps restant toutes les 30 s
```

- Un processus par cœur logique moins un (`--processus` pour changer).
- 5000 nœuds par coup (`--noeuds`) : bon compromis qualité/vitesse.
- Interruption sans perte : `kill` ou Ctrl+C, puis relancer la même commande pour reprendre.
- Environ 100 octets par position en texte : 100 M de positions ≈ 10 Go.
- Pour un premier essai rapide de toute la chaîne, `--positions 5000000` suffit.

Positions gardées : pas d'échec au roi, pas de mat annoncé, meilleur coup ni prise ni promotion,
hors des 8-9 demi-coups aléatoires de l'ouverture. Les parties sont arrêtées dès qu'elles sont
clairement gagnées (|note| ≥ 10 pions pendant 6 demi-coups) ou nulles.

## 2. Préparer les données

bullet se compile avec Rust (rustup.rs). `bullet-utils` n'a pas besoin de la carte graphique :

```bash
git clone https://github.com/jw1912/bullet.git && cd bullet
git checkout 5d70177680437b7c0ddf958bd4722d95afa78b0c
cargo build -r --bin bullet-utils
cd ../nnue
./preparer_donnees.sh donnees ../bullet/target/release/bullet-utils 8000
```

Résultat : `donnees/melange.data` (32 octets par position, 100 M ≈ 3,2 Go).

## 2 bis. Calibrer l'échelle

La cible d'entraînement mélange le résultat de la partie et la note de Stockfish convertie en
score attendu : `cible = 0,4 × résultat + 0,6 × sigmoïde(note / échelle)`. Pour que les deux soient
cohérents, l'échelle doit refléter la relation réelle entre note et résultat dans les données :

```bash
python3 calibrer_echelle.py donnees/donnees_*.txt
```

Sur un premier échantillon (Stockfish 16, 5000 nœuds), l'échelle optimale était d'environ 150 :
une note de +1 pion correspond à ~66 % de score attendu, +4 pions à ~94 %. La valeur de 400
habituelle dans les exemples de bullet sous-estimerait nettement ces positions.

## 3. Entraîner sur la carte graphique

ROCm doit voir la carte (`rocminfo | grep gfx` affiche `gfx1150`). Dans le BIOS, réserver au moins
8 Go de mémoire au GPU intégré.

Sur Ubuntu 26.04 : `sudo apt install rocm-dev`, utilisateur dans le groupe `render`, et ROCm est
sous `/usr` (pas `/opt/rocm`). Le rocBLAS d'Ubuntu (ROCm 7.1) n'a pas de noyaux pour gfx1150 (Radeon
890M) : on fait passer la carte pour une gfx1151 (même génération RDNA 3.5), ce qui fonctionne
(~2 millions de positions/s, une superbatch de 100 M en ~50 s).

```bash
cd nnue/entrainement
export HIP_PATH=/usr GCN_ARCH_NAME=gfx1151 HSA_OVERRIDE_GFX_VERSION=11.5.1
cargo run -r --features rocm -- ../donnees/melange.data 40 154
```

- Le troisième argument est l'échelle calibrée ci-dessus (400 par défaut).

- Le second argument est le nombre de « superbatches » (≈ 100 M de positions chacun). Commencer
  par 10 pour mesurer la vitesse.
- Un réseau est sauvegardé tous les 10 superbatches dans
  `checkpoints/echecs256-<n>/quantised.bin` : c'est ce fichier qu'utilisera le moteur.

### Poids du résultat de la partie

`cargo run -r --features rocm -- <données> <superbatches> <échelle> <poids du résultat> <nom>`

La cible est `poids × résultat + (1 − poids) × sigmoïde(note / échelle)`. La note de Stockfish
(recherche de 5000 nœuds) est précise à court terme mais ne voit pas au-delà de son horizon
(forteresses, finales nulles malgré un pion de plus) ; le résultat de la partie le voit, mais
il est bruité par les erreurs de jeu, d'autant plus que la position est loin de la fin. La
meilleure proportion se mesure : entraîner par exemple 0 / 0,2 / 0,4 (noms différents, pour ne
pas écraser les checkpoints) puis comparer les réseaux par match. **Mesuré par des matchs : 0,2 est le
meilleur** sur nos mélanges (notes Stockfish et Leela). À revoir seulement pour des données notées
par GrandRoque, plus courtes en vue : un poids plus fort pour elles seules, mêlé à leur note
avant l'entraînement, garderait 0,2 pour le reste.

## 4. Tester un réseau dans le moteur

Le moteur sait déjà lire `quantised.bin` (`core/engine/nnue.cpp`). Pour l'instant le réseau se
charge par l'adaptateur UCI, ce qui suffit pour les matchs :

```bash
uci/build.sh /tmp/echecs-uci
# options UCI :
#   setoption name EvalFile value /chemin/checkpoints/echecs256-40/quantised.bin
#   setoption name NnueScale value <échelle utilisée à l'entraînement>
```

Exemple de match d'un nouveau réseau contre le réseau intégré :

```bash
python3 uci/match.py --a /tmp/echecs-uci --b /tmp/echecs-uci --parties 200 --cadence 10+0.1 \
    --option-a EvalFile=/chemin/nouveau.bin --option-a NnueScale=154
```

Sans réseau chargé, le moteur garde exactement son comportement actuel. Une fois un réseau
retenu, il sera intégré directement dans les applications (Windows, Linux, Android, web).

Vérification : `core/tests/test_nnue.cpp` compare la mise à jour incrémentale au recalcul
complet (prises, promotions, en passant, roques, coup nul) ; le calcul lui-même a été comparé à
une implémentation de référence de l'inférence de bullet.

## 4 ter. Erreur de validation

L'erreur affichée par bullet est mesurée sur les données d'entraînement : elle baisse encore
quand le réseau commence à apprendre ses positions par cœur. bullet (révision 5d70177) prévoit
un jeu de validation dans ses réglages mais ne le calcule pas ; `valider.sh` le fait à part, sur
des parties jamais vues, avec l'évaluation du moteur (réseau quantifié).

```bash
# une fois : 1 M de positions de validation, autre graine donc d'autres parties (~20 min)
~/venv-echecs/bin/python gen_donnees.py --stockfish $(which stockfish) --sortie validation \
    --positions 1000000 --graine 777
cat validation/donnees_*.txt > validation.txt

# entraîner en sauvegardant toutes les 5 superbatches (6e argument)
cd entrainement && cargo run -r --features rocm -- ../donnees/melange.data 40 154 0.2 m200 5

# erreur de chaque sauvegarde, dans l'ordre
cd .. && ./valider.sh validation.txt m200 154 0.2
```

Tant que l'erreur de validation baisse, l'entraînement apprend encore. Si elle remonte alors
que celle de bullet continue de baisser, le réseau apprend par cœur : moins de superbatches ou
plus de données. Ne jamais mettre le dossier `validation/` dans les données d'entraînement.
Les chutes d'erreur aux divisions du taux d'apprentissage (45 % et 90 % des superbatches) sont
normales. L'erreur classe les réseaux dans le même ordre que les matchs (sur 12 000 positions :
v1 13,9 ; m45-r20 12,9 ; m85-r20 11,8, pour 85,6 si l'on prédit toujours 0,5), mais seul un
match mesure la force : un écart d'erreur ne se convertit pas directement en Elo.

## 4 bis. Intégrer un réseau dans les applications

Le réseau est compilé dans tous les exécutables (Windows, Linux, Android, web, bot, adaptateur
UCI) : `core/engine/nnue_reseau.inc`, chargé à l'initialisation du moteur. Pour changer de réseau :

```bash
python3 nnue/integrer_reseau.py nnue/reseaux/echecs256-v2.bin 154
```

puis recompiler les applications ; pour le web, `web/build_wasm.sh` et augmenter `ENGINE_VERSION`
(index.html) et `VERSION` (sw.js) pour forcer le rechargement chez les visiteurs.

Le réseau est la seule évaluation du moteur (l'ancienne évaluation à la main a été retirée),
pour tous les niveaux ; seules les finales élémentaires (roi + pion contre roi, mat à forcer
contre un roi seul) ont une connaissance dédiée dans core/engine/eval.cpp. L'adaptateur UCI
charge le réseau intégré ; `EvalFile` permet d'en essayer un autre.

Réseau intégré actuellement : `reseaux/echecs512x8k4-m410l400.bin` (512x8k4, 410 M de nos positions + 400 M de Leela harmonisées, 60 superbatches, échelle 154, poids du résultat 0,2 ; erreur de validation 10,60 ; **+19,6 ± 8,9 Elo contre m328-512x8k4**, H1 en 2 632 parties ; bench 9 428 708 nœuds avec les réglages d'avant le SPSA, **6 888 118** avec ceux du 26 novembre). Précédent : `reseaux/echecs512x8k4-m328.bin` (architecture 512x8k4 : 512 neurones, 8 seaux de sortie, 4 seaux de roi ; 328 M de positions, 60 superbatches, échelle 154, poids du résultat 0,2 ; erreur de validation 10,79 ; **+18,5 ± 9 Elo contre m328-512x8**, H1 en 2 928 parties). Précédents : `echecs512x8-m328.bin` (11,04 ; +21 contre m328k4), `echecs256x8k4-m328.bin` (11,37 ; +49 contre m220x8), `echecs256x8-m220.bin` (+37 contre m85-r20). Erreurs de validation sur 328 M : 256x8 11,93 ; 256x8k4 11,37 ; 256x8k8 11,41 ; 512x8 11,04 ; 512x8k4 10,79.

## 5. Affiner les marges de la recherche pour le réseau

Les marges de la recherche ont été réglées avec l'ancienne évaluation, qui avait la même échelle
(note du réseau ≈ 0,99 × note classique, mesuré sur 3349 positions). Elles s'affinent par des tests séquentiels (SPRT) contre lui-même :

```bash
# une fois : fastchess, et un livre d'ouvertures tiré des données
git clone https://github.com/Disservin/fastchess && make -C fastchess -j
python3 extraire_ouvertures.py donnees/donnees_*.txt > ouvertures.epd
uci/build.sh /tmp/echecs-uci          # depuis la racine du projet

# un test = une valeur d'une option contre la valeur actuelle
FASTCHESS=./fastchess/fastchess ./regler_marges.sh /tmp/echecs-uci reseaux/echecs256-v1.bin NnueRfp 70
```

| Option UCI | Rôle | Défaut | Valeurs à essayer |
|---|---|---|---|
| `NnueRfp` | élagage futile inversé, marge par profondeur | 50 (était 90 : 70 → +10,9 ± 7,7 Elo, H1 ; puis 50 contre 70 → +5,6 ± 4,5, H1 ; 110 → −27, H0) | 40 |
| `NnueAspiration` | demi-largeur de la fenêtre d'aspiration | 50 (35 → −8,6, H0 ; 70 → −5,3, abandonné) | — |
| `NnueNullDiv` | coup nul : (éval − beta) / ce nombre ajoute de la réduction | 150 (était 200 : 150 → +26,2 ± 13,1 Elo, H1 ; 250 → +8,3 ± 6,4, H1) | 100, 250 contre 150 |
| `NnueDelta` | quiescence : marge au-delà de la pièce prise | 200 (150 → −8,2, H0 ; 300 → +2,1 ± 4,7 après 9 656 parties, abandonné) | — |

fastchess arrête le test de lui-même : « H1 accepted » = la nouvelle valeur gagne, la garder ;
« H0 accepted » = pas de gain. Un test prend typiquement 1 à 4 heures sur 20 cœurs (cadence
8+0,08). À lancer quand la génération de positions ne tourne pas. Une valeur gagnante devient
le nouveau défaut (MargesRecherche dans core/engine/search.h).

## 6. Architectures : seaux de sortie et 512 neurones

L'entraînement accepte l'architecture en 7e argument ; le moteur la reconnaît d'après la taille
du fichier, sans autre réglage (option EvalFile, `integrer_reseau.py`, `valider.sh`) :

| Architecture | Couche cachée | Sortie | Paramètres | Fichier (octets, avant bourrage) |
|---|---|---|---|---|
| `256` | 256 par camp | 1 | ≈ 197 000 | 394 754 |
| `256x8` | 256 par camp | 8 seaux | ≈ 201 000 | 401 936 |
| `512` | 512 par camp | 1 | ≈ 394 000 | 789 506 |
| `512x8` | 512 par camp | 8 seaux | ≈ 402 000 | 803 856 |
| `256x8k4` | 256 par camp, 4 seaux de roi | 8 seaux | ≈ 790 000 | 1 581 584 |
| `512x8k4` | 512 par camp, 4 seaux de roi | 8 seaux | ≈ 1 580 000 | 3 163 152 |
| `256x8k8` | 256 par camp, 8 seaux de roi | 8 seaux | ≈ 1 580 000 | 3 154 448 |
| `512x8k8` | 512 par camp, 8 seaux de roi | 8 seaux | ≈ 3 150 000 | 6 308 880 |

Seaux de sortie : 8 couches de sortie au lieu d'une, celle qui sert dépendant du nombre de pièces
sur l'échiquier (seau = (pièces − 2) / 4 : 7 en début de partie, 0 en finale nue). Le réseau
juge différemment ouverture et finale, pour 2 % de paramètres en plus et sans ralentir le
moteur. 512 neurones : un réseau plus précis mais deux fois plus long à mettre à jour (≈ 25 à
35 % de nœuds par seconde en moins) et qui demande nettement plus de données.

Seaux de roi (`k4`, `k8`) : la première couche a 4 ou 8 jeux de poids, choisis pour chaque camp
par la case de son propre roi, avec symétrie horizontale (roi en e–h : échiquier retourné, g1
devient b1). `k4` : rangée 1 roi roqué ou dans le coin / roi au centre, rangée 2, au-delà.
`k8` : rangée 1 coin et petit roque / grand roque / centre, rangée 2 côté / centre, rangées 3–4,
5–6, 7–8 (le roi de finale n'est plus regroupé en une seule zone). Entraînés avec factorisation : un jeu de
poids commun aux 4 seaux apprend sur toutes les positions, chaque seau n'apprend que sa
correction, et les deux sont additionnés à l'enregistrement. Le moteur ne recalcule
l'accumulateur d'un camp que quand son roi change de seau ou de côté (≈ 5 à 10 % de vitesse).
La disposition des seaux est dans `entrainement/src/lib.rs` et `core/engine/nnue.cpp` ; les
tests du moteur vérifient que les entrées activées sont exactement celles de bullet
(`core/tests/test_entrees.cpp`, référence régénérée par `verifier_entrees.sh`).

Avant le premier vrai entraînement, vérifier une fois que le moteur lit chaque architecture
comme bullet l'évalue (quelques minutes, carte graphique nécessaire) :

```bash
./verifier_architectures.sh donnees/melange.data       # doit finir par « OK »
```

Comparaison sur les mêmes données (même échelle, même poids du résultat, sauvegarde toutes les
5 superbatches pour suivre l'erreur de validation) :

```bash
cd entrainement
cargo run -r --features rocm -- ../donnees/melange.data 40 154 0.2 a256   5 256
cargo run -r --features rocm -- ../donnees/melange.data 40 154 0.2 a256x8 5 256x8
cargo run -r --features rocm -- ../donnees/melange.data 60 154 0.2 a512   5 512
cargo run -r --features rocm -- ../donnees/melange.data 60 154 0.2 a512x8 5 512x8
cargo run -r --features rocm -- ../donnees/melange.data 40 154 0.2 a256k4 5 256x8k4
cargo run -r --features rocm -- ../donnees/melange.data 40 154 0.2 a256k8 5 256x8k8
cd .. && for n in a256 a256x8 a512 a512x8 a256k4 a256k8; do ./valider.sh validation.txt $n 154 0.2; done
```

L'erreur de validation se compare entre architectures (même jeu, même cible) ; la force se mesure
ensuite par match à temps égal, ce qui compte aussi le ralentissement du 512.

## 7. Données de Leela (binpacks de Stockfish)

Les données de Leela Chess Zero utilisées pour les réseaux de Stockfish sont publiques, converties
au format binpack de Stockfish (licences ODbL 1.0 / DbCL 1.0 : si le moteur est diffusé,
mentionner l'origine des données ; les données elles-mêmes se redistribueraient sous la même
licence). Elles sont bien meilleures que nos parties de Stockfish à 5 000 nœuds, et sans
commune mesure en quantité (plusieurs milliards de positions par fichier).

Fichiers : https://huggingface.co/datasets/linrock/test80-2024/tree/main (aussi test80-2023,
test80-2022, test79, test78, test77, test60). Prendre les `.min-v2.v6.binpack.zst` (déjà filtrés
et minimisés), par exemple :

```bash
sudo apt install zstd
mkdir -p ~/leela && cd ~/leela
# entraînement
wget -c https://huggingface.co/datasets/linrock/test80-2024/resolve/main/test80-2024-06-jun-2tb7p.min-v2.v6.binpack.zst
# validation : un AUTRE fichier (d'autres parties)
wget -c https://huggingface.co/datasets/linrock/test80-2023/resolve/main/test80-2023-12-dec-2tb7p.min-v2.v6.binpack.zst
zstd -d *.binpack.zst                  # bullet lit les .binpack décompressés
```

L'outil `binpack` (compilé avec l'entraînement : `cargo build -r --features rocm`) :

```bash
B=~/echecs_suite/nnue/entrainement/target/release/binpack
J=~/leela/test80-2024-06-jun-2tb7p.min-v2.v6.binpack
V=~/leela/test80-2023-12-dec-2tb7p.min-v2.v6.binpack
$B compter $J                          # positions, et combien passent le filtre

# Échelle propre à ces notes (unités de Stockfish, pas nos centipions) : ≈ 300 à 400
$B texte $J 2000000 100 > echelle_leela.txt
python3 ~/echecs_suite/nnue/calibrer_echelle.py echelle_leela.txt          # → S

# Jeu de validation, tiré de l'autre fichier
$B texte $V 1000000 200 > ~/echecs_suite/nnue/validation_leela.txt
```

Entraînement (les binpacks se donnent directement, plusieurs séparés par des virgules) :

```bash
cd ~/echecs_suite/nnue/entrainement
cargo run -r --features rocm -- $J 40 S 0.2 l256 5 256           # S : l'échelle calibrée
cd .. && ./valider.sh validation_leela.txt l256 S 0.2
```

Le filtre (src/lib.rs, celui de bullet et de Stockfish) écarte les 16 premiers demi-coups, les
positions en échec, les notes de mat et les positions dont le coup joué est une prise, une
promotion, un roque ou une prise en passant.

**Dans le moteur, garder NnueScale = 154** (EvalFile + NnueScale=154, et `integrer_reseau.py …
154`), quelle que soit l'échelle S de l'entraînement. L'échelle d'entraînement ne sert qu'à
fabriquer les cibles ; le réseau apprend la même grandeur (le logit de la probabilité de gain),
et 154 la convertit dans les unités de nos réseaux actuels, pour lesquelles les marges de la
recherche (RFP, coup nul…) ont été réglées.

## 8. Tester une modification de la recherche

`tester.sh` compare deux versions du moteur par un test séquentiel (SPRT, gain visé 5 Elo) et
s'arrête dès que le gain est prouvé (H1) ou réfuté (H0). Les essais de la recherche sont des
options UCI, désactivées par défaut (0) : une seule compilation suffit pour les deux camps.

```bash
cd ~/echecs_suite && bash uci/build.sh ~/echecs-uci           # moteur à tester
cd nnue
PAUSE_GEN=1 ./tester.sh fut75 "FutCalme=75" "FutCalme=100"   # B = essai, A = référence
grep -E "^(Elo|LLR)" resultats_tests/fut75.log | tail -2   # suivi
```

`PAUSE_GEN=1` suspend la génération de positions pendant le test et la reprend à la fin, même
après Ctrl+C. Autres variables : `MOTEUR_A` / `MOTEUR_B` (deux exécutables différents),
`CADENCE`, `ELO0` / `ELO1`, `FILS`, `LIVRE`.

Options d'essai disponibles (celles des essais abandonnés — ContHist, ContBonus, HistGravite,
IIR, NulPieces, Ameliore, SeeElag — ont été retirées du moteur ; leurs résultats restent
ci-dessous) :

| Option | Valeurs | Essai |
|---|---|---|
| `FutCalme` | 0 à 500 (100) | élagage futile des coups calmes : jusqu'à la profondeur 5, hors variation principale et hors échec, un coup calme qui ne donne pas échec est sauté si évaluation statique + FutCalme × profondeur ≤ alpha (après un premier coup légal cherché ; jamais près d'un score de mat). 0 = aucun |
| `CoupPartiel` | 0, 1 (1) | quand une profondeur est interrompue (temps ou nœuds épuisés), jouer le meilleur coup trouvé à cette profondeur s'il a déjà battu, en recherche terminée, le meilleur coup de la profondeur précédente (cherché en premier). Change le coup joué dans ≈ 2 à 5 % des cas |
| `ProbCut` | 0, 1 (0) | ProbCut : hors variation principale, à partir de `ProbProf`, une prise dont la SEE peut combler l'écart est cherchée à profondeur − 4 avec la fenêtre beta + `ProbMarge` ; si elle la dépasse, le nœud est coupé. Bench : −6 % de nœuds (marge 200) |
| `ProbMarge` | 50 à 600 (200) | marge au-dessus de beta, en centipions |
| `ProbProf` | 5 à 12 (5) | profondeur minimale de ProbCut |
| `CapHist` | 0, 1 (1) | historique des captures : chaque prise (pièce, case d'arrivée, pièce prise) reçoit un bonus quand elle provoque une coupure et un malus quand elle a été essayée sans succès avant la coupure ; il départage les prises (± 1024 autour de MVV-LVA) |
| `HistMenaces` | 0, 1 (1) | historique des coups calmes séparé en quatre selon que la case de départ et la case d'arrivée sont attaquées par l'adversaire (tri et réductions) |
| `Singuliere` | 0 à 7 (7) | extensions singulières : si le coup mémorisé (borne inférieure ou exacte, cherché à au moins profondeur − 3) reste seul au-dessus de sa note − `SingMarge` × profondeur quand on cherche la position sans lui à demi-profondeur, il est prolongé d'un niveau (1) ; +2 : multi-cut, le nœud est coupé si même cette note abaissée dépasse beta ; +4 : extension négative (−1 niveau) quand le coup mémorisé dépasse beta sans être unique |
| `SingProf` | 4 à 16 (8) | profondeur minimale des extensions singulières |
| `SingMarge` | 0 à 10 (2) | marge par niveau de profondeur sous la note du coup mémorisé |
| `NoeudsTemps` | 0, 1, 2 (1) | gestion du temps par la part des nœuds de la racine consacrée au meilleur coup (part p, dernière passe de la profondeur) : limite souple × clamp((1,5 − p) × 1,35 ; 0,5 ; 2) ; 90 % → × 0,81, 30 % → × 1,62. 1 = en plus du facteur de stabilité, 2 = à sa place |
| `TTSeaux` | 0, 1 (1) | table de transposition par groupes de 4 entrées (une ligne de cache) : une position va dans l'une des 4 ; mise à jour de la même position sauf si l'ancienne note est plus profonde de plus de 3 niveaux et de cette recherche (une note exacte remplace toujours, le coup est gardé si la nouvelle écriture n'en a pas) ; sinon remplacement de l'entrée vide, ou de la plus ancienne et la moins profonde (profondeur − 8 × âge, l'âge avançant à chaque recherche). 0 = une entrée par case, remplacée à chaque écriture |
| `SingLimite` | 0, 1 (1) | 1 = extensions singulières seulement à moins de 2 × la profondeur de l'itération (0 : à moins de 64 demi-coups) |
| `GestionTemps` | 0, 1 | (adaptateur UCI) 1 = limite souple de 1/30 du temps restant + 3/4 de l'incrément, ajustée en fin de profondeur par la stabilité du meilleur coup (× 2,0 s'il vient de changer, jusqu'à × 0,8 s'il est stable depuis 4 profondeurs) et la chute du score (jusqu'à × 1,6) ; pas de nouvelle profondeur au-delà de la moitié de cette limite ; limite dure de trois fois la souple, au plus un tiers du temps restant |

Essais :
- `ContHist=2` (ContBonus 32) contre `ContHist=0` : −44 ± 37 Elo après 222 parties.
- `ContHist=1 ContBonus=4` contre `ContHist=0` : −3 ± 13 après 1 314 parties (neutre, arrêté).
- `HistGravite=1 ContHist=2` contre `ContHist=0` : −3 ± 13 après 1 314 parties (neutre, arrêté).
  Historique de continuation abandonné : le tri (coups tueurs, coup réfutant le précédent)
  semble déjà capter ce qu'il apporte d'habitude.
- `GestionTemps=1` contre `GestionTemps=0` : **+73 ± 17 Elo, H1** (720 parties). Activée par
  défaut dans l'adaptateur UCI et appliquée au niveau Avancé des applications (souple 3 s,
  dure 10 s). Consommation équivalente sur 20 coups
  à 8+0,08 (4,5 s restantes contre 4,7), mais de 100 à 500 ms par coup selon la difficulté
  au lieu de ≈ 270 ms constants.

Essais de profondeur (préparés après `resoudre.py`, qui a montré que la profondeur limite
plus que l'élagage) : d'abord le taux de positions résolues à temps égal, puis un match pour
ceux qui l'améliorent :

```bash
P=analyse_defaites/positions_critiques.epd
~/venv-echecs/bin/python resoudre.py $P --temps 3 \
    --configs "normal=;iir=IIR=1;fut100=FutCalme=100;fut150=FutCalme=150;nul2=NulPieces=2"
PAUSE_GEN=1 ./tester.sh iir "IIR=1"
PAUSE_GEN=1 ./tester.sh fut100 "FutCalme=100"
PAUSE_GEN=1 ./tester.sh nul2 "NulPieces=2"
```

Résultats :
- `resoudre.py` à 3 s, deux passages : normal 39,5 / 39,0 %, `IIR=1` 40,0 %, `FutCalme=150`
  47,0 / 38,0 %, `NulPieces=2` 51,0 / 42,5 %. Mesure bruitée (charge de la machine) et non
  prédictive : les positions critiques sont des cas rares, triés exprès.
- `NulPieces=2` : −4,6 ± 7 Elo après 3 754 parties, arrêté (vers H0). Abandonné.
- `FutCalme=150` : **+49 ± 14 Elo, H1** (988 parties). Activé.
- `FutCalme=100` contre `FutCalme=150` : **+14 ± 7 Elo, H1** (3 856 parties). Valeur par défaut : 100.
- `FutCalme=75` contre `FutCalme=100` : H0 (gain inférieur à 5 Elo). On garde 100.
- `FutCalme=200` contre `FutCalme=150` : neutre après 240 parties, arrêté (100 déjà meilleur).
- `Ameliore=3` : **−21 ± 11 Elo, H0** (1 704 parties).
- `CapHist=1` : +4 ± 15 Elo après 976 parties (neutre, légèrement positif) ; tri meilleur au
  thermomètre (92,3 % au premier coup contre 91,5 %). Activé par défaut.
- `HistMenaces=1` (avec CapHist) : ≈ +6 à +7 Elo en match (+20 ± 18 après 1 000 parties, puis
  moins), positif. Tri meilleur au thermomètre (rang moyen 0,269 contre 0,284). Activé par défaut.
- `LmrHist=8000` (réductions guidées en continu par l'historique) : H0. Moins de nœuds à
  profondeur fixe (jusqu'à −13 %), mais pas d'Elo. Abandonné.
- `Singuliere=7` (extensions singulières, multi-cut, extension négative ; profondeur ≥ 8, marge
  2 × profondeur) : **+41 ± 13 Elo, H1** (1 150 parties). Activé par défaut.
- `SingProf=6 SingMarge=1` contre `8` et `2` : +5,6 ± 7 Elo après 3 356 parties (LLR 0,88, arrêté),
  positif depuis le début. Adoptés par défaut.
- `TTSeaux=1 SingLimite=1 SingProf=8 SingMarge=2` contre la version précédente (ancienne table,
  6/1) : +4,4 ± 5,8 Elo après 5 720 parties (LOS 93 %), à 8+0,08 avec 16 Mo (table peu remplie).
  Adoptés par défaut ; le gain doit grandir en partie longue et avec une petite table.
- `NoeudsTemps=1` : +5 ± 8 Elo après 3 138 parties (LLR 0,77, arrêté), positif. Adopté par défaut.
  `NoeudsTemps=2` (sans le facteur de stabilité) contre `=1` : −9 ± 12 après 1 316 parties, rejeté.
- `CorrHist=1` (historique de correction, une table par structure de pions) : −2 ± 10 Elo après
  1 788 parties, en baisse ; arrêté. Gardé en option, désactivé (à revoir avec plusieurs tables).
- Table de transposition en quiescence : `QsTT=2` (lecture seule) −20 Elo, H0 ; `QsTT=1`
  (complète, avec prélecture) négatif aussi. Retirée. La prélecture de la table, ajoutée pour
  l'occasion, est gardée : ≈ +9 % de nœuds/s, recherche identique.
- `CoupPartiel=1` : −1 ± 8 Elo après 2 554 parties à la pendule (neutre, attendu : la gestion du
  temps s'arrête presque toujours entre deux profondeurs). Activé par défaut : il agit surtout
  à temps fixe par coup (`go movetime`) et en nœuds fixes (`go nodes`).
- `SeeElag=100` : Elo négatif, H0. `Ameliore=1` : Elo négatif, H0. Tous deux abandonnés :
  FutCalme semble déjà couvrir ce que ces élagages apportent ailleurs.

Essais suivants (référence : FutCalme=100, défaut) :

```bash
PAUSE_GEN=1 ./tester.sh ameliore3 "Ameliore=3"
PAUSE_GEN=1 ./tester.sh see100 "SeeElag=100"
```

Un essai qui donne H1 devient la valeur par défaut (core/engine/search.h) ; sinon il est retiré.

## 9. Analyser les défaites

`analyser_defaites.py` fait analyser par Stockfish à pleine force (l'« arbitre ») chaque position
des parties perdues d'un match fastchess, et cherche dans chacune l'erreur décisive : le premier
coup qui fait perdre au moins 20 % d'espérance de gain depuis une position pas encore perdue, et
différent du coup de l'arbitre. Sans erreur de ce genre, la défaite est un glissement progressif ;
on note la phase où elle bascule.

```bash
cd ~/echecs_suite/nnue
~/venv-echecs/bin/python analyser_defaites.py match_sf3000_v7.pgn --stockfish $(which stockfish)
cat analyse_defaites/rapport.txt
```

Catégories de l'erreur décisive : tactique ratée (le bon coup, ou la réfutation de notre coup,
est une prise, un échec ou une promotion), le moteur se croyait bien (sa propre évaluation,
notée dans le PGN, dépasse d'au moins 150 celle de l'arbitre après le coup), jouée avec peu de
réflexion, finale de 7 pièces ou moins, positionnelle. Le dossier de sortie contient aussi
`erreurs.csv` (une ligne par défaite) et `positions_critiques.epd` (positions fautives avec le bon
coup, utilisables comme jeu de test). Options : `--profondeur` (16), `--fils`, `--seuil` (0.20),
`--nulles` (analyser aussi les nulles, pour les parties gagnantes gâchées), `--moteur` (nom du
moteur dans le PGN, « echecs »).

## 10. Résoudre les positions critiques : profondeur ou élagage ?

`resoudre.py` fait chercher le moteur sur un fichier EPD (`bm` : bons coups ; par exemple
`positions_critiques.epd` d'analyser_defaites.py) et compte les positions résolues, pour
plusieurs configurations et limites à la fois. Deux diagnostics :

```bash
cd ~/echecs_suite/nnue
P=analyse_defaites/positions_critiques.epd
# 1. Le taux de réussite monte-t-il avec le temps ? (oui : manque de profondeur)
~/venv-echecs/bin/python resoudre.py $P --temps 0.3,3,30
# 2. À profondeur égale, quel élagage cache les bons coups ?
~/venv-echecs/bin/python resoudre.py $P --profondeur 12 --configs \
    "normal=;sans_rfp=Desactiver=1;sans_nul=Desactiver=2;sans_lmr=Desactiver=4;sans_qs=Desactiver=24"
```

L'option de diagnostic `Desactiver` (somme de drapeaux, 0 en jeu) désactive : 1 l'élagage
futile inversé, 2 le coup nul, 4 les réductions LMR, 8 l'élagage delta et 16 le rejet des prises
perdantes en quiescence. Sans LMR, la recherche est beaucoup plus lente : rester vers la
profondeur 10 à 12. Le résultat se lit aussi par catégorie (tactique, jugement, finale…).

Premiers résultats (analyse de 386 défaites contre Stockfish 3000, profondeur 16) : 48 % de
glissements progressifs (71 % basculent en milieu de partie) ; parmi les erreurs décisives, 79 %
où le moteur se croyait bien, 55 % de tactiques ratées, 20 % en finale ; 13 % de parties gagnantes
gâchées ; 3 % seulement liées au temps.

## 11. Estimer la cote CCRL Blitz

Tournoi « gauntlet » (le moteur contre chacun, jamais les adversaires entre eux) contre des
moteurs open source classés sur la liste CCRL Blitz, aux conditions de cette liste ramenées au
serveur : 2'+1" sur un i7-4770k, un cœur, pas de ponder.

```bash
cd ~/echecs_suite/nnue
./installer_moteurs.sh          # une fois : ≈ 2 min, dans nnue/moteurs/
./match_ccrl.sh                 # calibration + 1 500 parties + cote estimée
```

`installer_moteurs.sh` récupère sur GitHub la version exacte classée de chaque adversaire et la
compile pour ce processeur (corrections de compilation pour GCC récent, sans toucher au jeu),
plus Stockfish 10 pour la calibration. Adversaires (`moteurs_ccrl.txt`, liste du 21/11/2026) :
Stash 37.0 (3417), Halogen 11 (3425), Igel 3.0.5 (3446), Koivisto 6.0 (3487), Halogen 12 (3525)
(liste du 24/11/2026). Aussi installables : Koivisto 3.0 (3020), Stash 28.0 (3082), Weiss 1.3
(3137), Halogen 10 (3210), Stash 32.0 (3240), Weiss 2.0 (3318).

`match_ccrl.sh` mesure la vitesse de la machine avec autant de bench de Stockfish 10 simultanés
que de parties simultanées (référence CCRL : 1 917 886 nœuds/s), divise 120+1 par le rapport de
vitesse, suspend la génération de positions (seulement les processus de gen_donnees.py), joue
300 parties contre chaque adversaire et calcule la cote (`cote_ccrl.py` : la cote pour laquelle
le score attendu contre les adversaires égale le score obtenu). Variables : `RONDES` (150),
`CADENCE` (impose la cadence), `FILS`, `MOTEUR`, `LIVRE`.

Comparer deux réglages du moteur contre les mêmes adversaires : `OPTIONS="Singuliere=0 NoeudsTemps=0"
NOM=ccrl_sans ./match_ccrl.sh` (options UCI de notre moteur, résultats sous `resultats_tests/ccrl_sans*`).

Résultats : `resultats_tests/match_ccrl_cote.txt`, parties dans `match_ccrl.pgn`. Marge typique
±25 Elo ; l'estimation suppose que les cotes CCRL des adversaires restent celles de la liste.

Premier résultat (moteur v8, 200 parties à 145,6+1,21, 22 parties simultanées) : **3308 ± 39**,
72 % des points, performances homogènes contre les cinq adversaires (3297 à 3339). Le
« ≈ 3065 » mesuré contre Stockfish bridé (UCI_Elo) n'est donc pas sur l'échelle CCRL. Avec
72 % des points, les adversaires sont un peu faibles : pour la suite, viser des moteurs de 3250
à 3450 (fait : la liste ci-dessus remplace Koivisto 3.0, Stash 28.0 et Weiss 1.3).

Deuxième mesure (23/11, moteur avec FutCalme, CapHist, HistMenaces, compilation native, tri et
prélecture accélérés, réseau 512x8k4 m328 ; adversaires 3210 à 3425, 200 parties) : **3420 ± 38**,
63 % des points (+112 depuis la première mesure). Performances : Halogen 10 3465, Stash 32 3468,
Weiss 2.0 3371, Stash 37 3470, Halogen 11 3355.

Troisième mesure (24/11 midi, + extensions singulières, NoeudsTemps ; nouveaux adversaires 3417
à 3525) : **3407 ± 35**, 42,5 %. Contre les deux adversaires communs, performance inchangée
(Stash 37 3452, Halogen 11 3381, moyenne 3416 contre 3412) : les gains de recherche mesurés contre
nous-mêmes (+50) ne se retrouvent pas ici. Halogen 12 (3322) et Koivisto 6 (3398) nous dominent.

Même tournoi sans les réglages du matin (`OPTIONS="Singuliere=0 NoeudsTemps=0"`, 200 parties) :
**3379 ± 33**. Écart avec la version actuelle : **+28** (marge ≈ ±48 sur la différence). Les gains
mesurés contre nous-mêmes (+50) se retrouvent à peu près pour moitié contre d'autres moteurs.

## 12. Publication : GrandRoque

Nom public du moteur : **GrandRoque** (« Roque » est déjà pris sur CCRL). `uci/build.sh` compile
désormais en `-O3 -march=native -flto` (≈ +20 à 25 % de nœuds/s par rapport à l'ancien `-O2`
générique, recherche identique). Tri des coups sans allocation (insertion stable au lieu de
`std::stable_sort`, qui allouait un tampon à chaque nœud) et paresseux (les trois premiers coups
choisis un à un, le reste trié seulement s'il faut aller plus loin) : ≈ +10 % de nœuds/s, ordre
et recherche identiques. Un calcul SIMD écrit à la main pour le réseau (AVX2/AVX-512) a été
essayé : aucun gain mesurable, le compilateur vectorisait déjà ces boucles ; le réseau ne pèse
qu'environ 20 % du temps. Exécutables Windows statiques, réseau intégré :

```bash
sudo apt install g++-mingw-w64-x86-64-posix      # une fois
uci/build_windows.sh                              # uci/windows/GrandRoque-1.0-{avx2,sse42}.exe
```

Publication CCRL : pas d'inscription, un message sur TalkChess (forum général, fil des nouvelles
versions de l'année) avec un lien de téléchargement.

## 12 ter. Tables Finny (seaux de roi)

Quand un roi change de seau, l'accumulateur de son camp doit être recalculé. La table Finny garde,
par camp et par configuration du roi (seau × symétrie), le dernier accumulateur calculé et les
pièces correspondantes : on ne rajoute ou retire que les pièces qui diffèrent. Résultat identique
(`bench` inchangé, tests incrémental = complet sur les 8 architectures). Gain mesuré : ≈ +2 % en
256x8k4, ≈ +4 % en 256x8k8, ≈ 0 en 512x8k4 (les changements de seau sont rares).

## 12 quater. Profil du 16 décembre 2026 et dernières optimisations

Profil du bench au compte d'instructions (callgrind, réseau 1536x8k8), hors démarrage : réseau
(accumulateur + sortie) ≈ 40 %, negamax/quiescence/sélecteur ≈ 20 %, tri des coups ≈ 6 %,
jouer/déjouer ≈ 8 %, see/échecs/attaques ≈ 10 %, génération ≈ 3 %. Il ne reste pas de gros poste.

- Nombres magiques en constantes (plus de recherche au lancement : démarrage 0,22 s → 0,035 s)
  et tables d'attaque dans un seul tableau, `rookAttacks`/`bishopAttacks` en ligne.
- Pièces clouées (`Board::clouees`) : hors échec, un coup qui n'est ni un coup de roi, ni une
  prise en passant, ni celui d'une pièce clouée est légal sans test d'échec après coup.
Bench identique (1 137 731 nœuds), tous les tests passent. −0,5 % d'instructions dans la
recherche ; le gain réel (moins d'accès mémoire) se mesure sur le serveur avec `vitesse.sh`.

## 12 bis. Mesurer la vitesse : `bench`

```bash
~/echecs-uci bench          # profondeur 13 sur 12 positions, un fil, table neuve
~/echecs-uci bench 16       # plus long, plus stable
```

« Nodes searched » est l'empreinte de la recherche : deux versions qui cherchent exactement de la
même façon donnent le même total (une optimisation de vitesse ne doit pas le changer).
Référence avec CapHist activé : voir la sortie de `bench` après chaque changement de recherche.
La dernière ligne mesure la qualité du tri : part des coupures bêta obtenues dès le premier coup
essayé, et rang moyen du coup qui coupe (0 = premier). Des options d'essai peuvent suivre la
profondeur : `~/echecs-uci bench 15 CapHist=1`.

Profondeur 15 : normal 91,5 % au premier coup, rang moyen 0,304 ; `HistMenaces=1` 91,6 % et
0,283 ; `CapHist=1` 92,3 % et 0,283 (mais 5 à 7 % de nœuds en plus : les réductions dépendent
de l'historique). Le tri est déjà bon ; ces deux options l'améliorent un peu.

Pour un changement de réductions, le total de nœuds à profondeur fixe varie beaucoup d'une
profondeur à l'autre (quelques positions pèsent lourd) : comparer plusieurs profondeurs.
`LmrHist=8000` : 3,37 M / 9,92 M / 31,1 M nœuds aux profondeurs 12 / 14 / 16 contre 3,40 / 10,17
/ 35,6 M, tri un peu meilleur ; `LmrPrises=1` : 3,51 / 9,08 / 51,4 M, irrégulier.

« Nodes/second » mesure la vitesse ; elle varie de ±10 % d'un lancement à l'autre, comparer
plusieurs lancements alternés. Même format que Stockfish et OpenBench.

La ligne « Branchement » donne le facteur de branchement effectif : nœuds cumulés d'une
itération divisés par ceux de la précédente (combien coûte un demi-coup de plus), puis la moyenne
géométrique des cinq dernières. Plus il est bas, plus la recherche élague.

### Comparer avec un autre moteur : `branchement.py`

Mêmes 12 positions, `go depth N` (un fil, 16 Mo, table neuve) pour chaque moteur UCI :

```bash
python3 branchement.py --moteurs gr=$HOME/echecs-uci sf=/usr/games/stockfish --profondeur 16
```

Mesure du 1er décembre 2026 (m410l400, Stockfish 16), nœuds cumulés des 12 positions :

| profondeur | 1 | 3 | 5 | 8 | 10 | 13 | 16 |
|---|---|---|---|---|---|---|---|
| GrandRoque | 1 327 | 13 687 | 61 501 | 498 075 | 1,44 M | 6,89 M | 45,5 M |
| Stockfish | 715 | 1 942 | 3 252 | 29 429 | 71 308 | 360 193 | 1,43 M |
| rapport | 1,9 | 7 | 19 | 17 | 20 | 19 | 32 |

Branchement moyen p12-p16 : GrandRoque 1,76, Stockfish 1,58. Coupures au premier coup : 90 %.
Lecture : le tri est bon et, en profondeur, le branchement est proche de celui de Stockfish ;
l'écart (≈ 20 fois plus de nœuds à profondeur égale) se crée presque entièrement entre les
profondeurs 2 et 5, puis reste à peu près constant. Ce sont donc les **sous-arbres proches des
feuilles** que Stockfish élague bien mieux (élagage par nombre de coups, SEE des coups calmes et
des prises, futilité guidée par l'historique) — d'où des pistes à re-tester, abandonnées quand le
tri et l'évaluation étaient plus faibles (LMP, élagage SEE).

## 12 quater. Tables de finales Syzygy

GrandRoque lit les tables Syzygy avec Fathom (`core/engine/fathom/`, licence MIT, Ronald de Man,
basil00, Jon Dart), dans l'adaptateur UCI Linux et Windows seulement (`-DGRANDROQUE_SYZYGY` ; le
web, Android et les applications n'en ont pas). Options UCI : `SyzygyPath` (dossier, vide =
désactivé), `SyzygyProbeLimit` (pièces au plus, 7 par défaut). Les infos affichent `tbhits`.

- À la racine : seuls les coups qui gardent le meilleur résultat, et parmi eux le plus court vers
  le prochain coup de pion ou prise s'ils gagnent (le plus long s'ils perdent).
- Dans la recherche : après une prise ou un coup de pion (compteur des 50 coups à zéro), avec peu
  de pièces : gagné ou perdu ±25 000 en borne, nul exact, rangé dans la table de transposition.

Vérifié avec les tables de test de python-chess (3 et 4 pièces) : 105 positions sur 105 où le coup
joué garde le meilleur résultat ; tour contre roi converti en 27 demi-coups au lieu de 37.

```bash
./installer_tables.sh                       # 3-4-5 pièces (≈ 1 Go) dans ~/syzygy
SYZYGY=~/syzygy RONDES=20 ./match_ccrl.sh   # tournoi aux conditions CCRL, tables pour tous
```

## 13. Générer les données avec GrandRoque (auto-apprentissage)

GrandRoque gère `go nodes N` (recherche bornée en nœuds, dernière profondeur complète gardée) :
`gen_donnees.py` peut donc le faire jouer contre lui-même à la place de Stockfish.

```bash
~/venv-echecs/bin/python gen_donnees.py --stockfish ~/echecs-uci --noeuds 50000 \
    --sortie donnees_gr --positions 10000000
```

Notre recherche consomme plus de nœuds que Stockfish aux faibles profondeurs : à 5 000 nœuds
elle n'atteint que la profondeur 4 environ (Stockfish : 8 à 9). Compter 30 000 à 100 000 nœuds par
coup (profondeur 7 à 9), soit une génération 3 à 5 fois plus lente qu'avec Stockfish à 5 000.

### Contre d'autres moteurs, avec un noteur unique

Des parties de GrandRoque contre des moteurs de force proche donnent les positions où lui se
trompe, que Stockfish contre lui-même ne visite jamais. `--adversaires` fait jouer le joueur
(`--stockfish`) contre un adversaire tiré au hasard à chaque partie (couleur au hasard) ; le
mettre lui-même dans la liste garde aussi des parties contre lui-même. `--noteur` donne le moteur
qui note **toutes** les positions : chaque moteur a sa propre échelle, il en faut un seul (il
décide aussi quelles positions sont calmes et quand adjuger). Si le moteur au trait est le noteur,
une seule recherche sert aux deux. `--livre` (EPD ou PGN, p. ex. 8moves) remplace l'ouverture
aléatoire, suivie de `--aleatoires` demi-coups au hasard (défaut 2 : à nœuds fixes, même
ouverture et mêmes moteurs redonneraient la même partie). Un moteur qui plante est relancé.

```bash
nohup ~/venv-echecs/bin/python gen_donnees.py --stockfish ~/gr-gen --noeuds 10000 \
    --adversaires soi=$HOME/gr-gen:10000 koivisto=$HOME/moteurs/koivisto:8000 \
                  halogen=$HOME/moteurs/halogen:8000 \
    --noteur /usr/games/stockfish:5000 --livre 8moves_v3.pgn \
    --sortie donnees_gr --graine 30 --positions 100000000 > gen_gr.log 2>&1 &
~/venv-echecs/bin/python gen_donnees.py --bilan --sortie donnees_gr   # score contre chacun
```

`--syzygy ~/syzygy` arrête la partie dès qu'il reste au plus `--syzygy-pieces` pièces (défaut 3, rois
compris), avec le résultat exact des tables. Sans cela, les finales triviales (roi + pion contre
roi, roi + tour contre roi) se jouaient jusqu'au bout : sur 3,6 M de positions générées par
GrandRoque (livre 8moves, 2 demi-coups aléatoires), 3,3 % de doublons, toutes les plus répétées
à 3 pièces. Réglage retenu (7 décembre 2026) : GrandRoque à 20 000 nœuds contre lui-même et
contre Stockfish à 4 000 nœuds (51 %), noté par Stockfish à 5 000 nœuds, `nice -n 19`, ≈ 15 M
positions par jour.

Le bilan (`parties_XX.log`) sert à régler les nœuds des adversaires : viser 40 à 60 % de score,
sinon le résultat des parties dit surtout qui joue le mieux, pas ce que vaut la position. Avec un
noteur différent du joueur, compter environ deux recherches par position. Sans `--noteur`, le
joueur note tout (auto-apprentissage pur). Même format de sortie : `preparer_donnees.sh` s'applique.

## 14. Quand générer avec GrandRoque : `comparer_notes.py`

Note un échantillon de positions avec une référence profonde (Stockfish à 1 M de nœuds), puis avec
chaque candidat à son budget de génération, et mesure l'écart : écart moyen en centipions, erreur
en probabilité de gain (comme la perte d'entraînement), la même après mise à l'échelle (un moteur
peut noter juste sur une autre échelle, que le paramètre d'échelle de l'entraînement corrige),
accord sur le camp qui est mieux, et temps par position.

```bash
pkill -STOP -f gen_donnees.py; pkill -STOP stockfish          # génération en pause
~/venv-echecs/bin/python comparer_notes.py validation.txt -n 2000 \
    --reference /usr/games/stockfish:1000000 \
    --candidats "sf5k=/usr/games/stockfish:5000" "gr20k=$HOME/echecs-uci:20000" \
                "gr50k=$HOME/echecs-uci:50000" "gr100k=$HOME/echecs-uci:100000"
pkill -CONT stockfish; pkill -CONT -f gen_donnees.py
```

Quand un budget de GrandRoque atteint l'erreur calibrée de Stockfish à 5 000 nœuds pour un temps
par position acceptable, ses notes valent celles de Stockfish : essayer un mélange (par exemple
80 % Stockfish, 20 % GrandRoque) et le comparer en match (pas avec `valider.sh`, dont les notes
viennent de Stockfish et favorisent un réseau qui l'imite).

Une référence Stockfish avantage Stockfish. Mesure sans biais : `--reference resultat` juge chaque
noteur sur la prédiction du résultat réel de parties jouées par un tiers (Leela), avec le meilleur
facteur d'échelle pour chacun, et donne la marge ± 2σ de chaque écart :

```bash
~/venv-echecs/bin/python comparer_notes.py validation_leela_fin.txt -n 20000 --echelle 154 \
    --reference resultat \
    --candidats "sf5k=/usr/games/stockfish:5000" "gr20k=$HOME/gr-gen:20000" "gr100k=$HOME/gr-gen:100000"
```

## Format de `quantised.bin`

Entiers 16 bits petit-boutistes, dans cet ordre (matrices en colonnes, voir la doc de bullet),
avec H = 256 ou 512 neurones par camp et S = 1 ou 8 seaux de sortie :

1. `l0w` : 768 × H poids, quantifiés × QA. Pour l'entrée `i`, ses H poids sont contigus.
2. `l0b` : H biais, × QA.
3. `l1w` : S × 2H poids de sortie, × QB. Pour chaque seau (enregistré transposé par bullet,
   `.transpose()`), H poids pour le camp au trait puis H pour l'autre.
4. `l1b` : S biais, × QA × QB.

Le fichier est complété par des zéros jusqu'à un multiple de 64 octets.

Indice d'entrée (Chess768), du point de vue d'un camp : `64 × (6 × couleur relative + type de pièce) + case`,
avec couleur relative 0 = ses pièces, 1 = celles de l'adversaire, types pion, cavalier, fou,
tour, dame, roi, et la case retournée verticalement (`case ^ 56`) pour le camp noir.

## Résultats

| Réseau | Données | Contre l'évaluation classique | Contre Stockfish 16 bridé à 2650 (160 parties, 10+0,1) |
|---|---|---|---|
| `reseaux/echecs256-v1.bin` (échelle 154) | ~30 M positions, 10 superbatches | +46 =8 −0 (54 parties) | +85 =54 −21 : 70 %, ≈ 2800 |
| Évaluation classique (référence) | — | — | 32 à 38 % selon le match, ≈ 2520-2565 |

Tournoi sur le serveur d'entraînement (Stockfish récent bridé à 2650, 8+0,08, 1200 parties par
joueur) : `echecs256-m45-r20` (45 M de positions, 20 % de résultat) +348 Elo par rapport à
Stockfish 2650, v1 +226, évaluation classique −199. Mélange du résultat (45 M, 15 superbatches) :
20 % > 0 % (≈ +20) > 40 % (≈ −60).

Marges réglées pour le réseau (SPRT, voir 5) : RFP 90 → 50 (≈ +16), coup nul 200 → 150 (≈ +26).
Avec ces marges, m45-r20 contre Stockfish récent bridé à 3000 : −85 ± 47 (200 parties), ≈ 2915.

Quantité de données (même architecture, 30 superbatches, résultat 20 %) : `echecs256-m85-r20`
(85 M de positions) bat m45-r20 de +60 ± 17 Elo (1000 parties). Sur ces 85 M, la sauvegarde à
20 superbatches fait jeu égal avec celle à 30 (+6 ± 24) : la durée d'entraînement suffit, c'est
la quantité de données qui limite. Génération poursuivie vers 200 M.

Moteur v4 (m85 + marges réglées) contre Stockfish récent bridé à 3000, 8+0,08 : −49 ± 18 Elo
(1000 parties), ≈ 2950. Moteur v7 (m220x8 + gestion du temps), mêmes conditions : **+6 ± 19 Elo**
(1000 parties), ≈ 3005. Moteur v8 (v7 + élagage futile des coups calmes, marge 100) : **+66 ± 19
Elo** (1000 parties), ≈ 3065. Contre r20 en conditions identiques : −85 ± 47 (200 parties).

Données de Leela (binpack test80-2024-06, 1,76 milliard de positions après filtre, échelle
calibrée 291) : `l256` (256, 40 superbatches) perd −48 ± 26 Elo contre m85 (440 parties), bien
que meilleur sur des positions de Leela (erreur 17,0 contre 19,2). Sur nos positions, il fait
moins bien (13,7 contre 11,8 pour m85, 12,9 pour m45), surtout quand un camp est nettement
gagnant : les données de Leela ne ressemblent pas aux positions de notre recherche et Leela
note plus prudemment les gros avantages. L'échelle n'est pas en cause (mêmes notes que m85 pour
un à deux pions d'écart). Abandonné au profit de nos propres données.

220 M de nos positions, 40 superbatches (≈ 18 passes ; erreur de validation quasi plate de 20 à
35, donc durée suffisante) : m220 (256) 12,22 et **m220x8** (256 + 8 seaux de sortie) 12,07,
contre 12,56 pour m85 (200 000 positions de validation). En match, **m220x8 bat m85 de +37 ± 15
Elo** (1000 parties). Les seaux de sortie apportent environ un tiers du gain, sans ralentir le
moteur.

## Multicœur et tests

Depuis la recherche multicœur, `fastchess` peut comparer un fil contre plusieurs :
`--option-a Threads=1 --option-b Threads=4`. Pour les réglages (marges, réseau), garder
`Threads=1` des deux côtés : la recherche parallèle n'est pas déterministe, et elle ajoute du
bruit sans rien changer à ce que l'on mesure. Compter un cœur par fil : deux moteurs à 4 fils
et `-concurrency 2` occupent 8 cœurs.


### Nettoyage (24 novembre 2026)
Options abandonnées retirées du code (le moteur les ignore désormais) : `CorrHist` (historique de
correction, −2 Elo), `LmrHist` (LMR ajustée en continu par l'historique, neutre), `LmrPrises`
(LMR des prises perdantes, neutre), `ContHist`/`ContDiv` (historique de continuation : H0 vidé à
chaque coup, et encore négatif gardé toute la partie, −8 ± 14 après 1 000 parties). Bench inchangé : 9 961 625 nœuds.


### Réseaux de 1 024 neurones (25 novembre 2026)
Le moteur, l'entraînement (bullet) et les outils (`integrer_reseau.py`, `verifier_architectures.sh`,
tests) acceptent désormais 1 024 neurones par camp : architectures `1024`, `1024x8`, `1024x8k4`
et `1024x8k8`. Le moteur reconnaît le réseau à sa taille (6 326 288 octets de poids pour 1024x8k4).
Les accumulateurs de la pile sont rangés au pas de la largeur du réseau chargé : un réseau de 512
garde la même vitesse (≈ −2 %, dans le bruit de mesure) et le même bench (9 961 625).

Entraînement prévu sur les 800 M de positions, en parallèle du 512x8k4 :

    cargo run -r --features rocm -- ../donnees/melange.data 60 154 0.2 m800-1024k4 5 1024x8k4

Le 1024 calcule environ deux fois plus par évaluation (vitesse du moteur ≈ −30 à −40 %) : il doit
gagner assez en précision pour compenser. Vérifier d'abord le format une fois sur le serveur :
`./verifier_architectures.sh donnees/melange.data 1024x8k4`.


### Réglage automatique SPSA (25 novembre 2026)
20 paramètres numériques de la recherche sont exposés comme options UCI, aux valeurs d'avant
(bench inchangé, 9 961 625) : `NnueRfp`, `RfpProf`, `FutCalme`, `FutProf`, `NnueDelta`,
`NnueNullDiv`, `NulBase`, `NulPente`, `LmrBase`, `LmrDiv` (formule LMR × 100), `LmrHistPlus`,
`LmrHistMoins`, `LmrRang`, `LmrProf`, `SingProf`, `SingMarge`, `CapBonus`, `CapPlafond`,
`CapPoids`, `NnueAspiration` (et `ProbMarge`). Liste et bornes : `parametresReglables()` dans
core/engine/search.cpp.

`spsa.py` les règle tous ensemble (SPSA, formules d'OpenBench) ; paramètres, pas et vitesses dans
`spsa_parametres.txt` (une ligne en commentaire = paramètre fixe). Budget conseillé 40 000 à 60 000
parties à 8+0.08, soit une à deux nuits sur 22 cœurs. Reprise automatique après un arrêt
(état dans `spsa_etat.json` ; le supprimer pour repartir de zéro).

    PAUSE_GEN=1 nohup ./spsa.py > spsa.out 2>&1 &
    tail -n 3 resultats_tests/spsa.log          # suivi : θ courant à chaque itération

À la fin, la commande SPRT qui vérifie les valeurs trouvées contre les réglages actuels est affichée.
À lancer après le nouveau réseau : les marges dépendent de la précision et de l'échelle de l'évaluation.


### Données de Leela harmonisées sur Stockfish (25 novembre 2026)
Notre essai l256 avait échoué en partie parce que Leela note les gros avantages bien plus
prudemment que Stockfish. `calibrer_leela.py` fait noter un échantillon de positions de Leela par
Stockfish (5 000 nœuds, même filtre que gen_donnees.py) et mesure, par seau de matériel, la note
correspondance par quantiles entre les notes de Leela et de Stockfish (mats comptés à ±3000) ; `binpack harmoniser`
applique cette courbe à tout le binpack (au-delà des points mesurés : pente 1). Vérifié sur des
données simulées (notes « comprimées » par une tangente hyperbolique) : la courbe retrouve la
correspondance (Leela 200 → 225, attendu 208 ; 400 → 498, attendu 483) et l'écart avec Stockfish
passe de 315 à 138.

    cd ~/echecs_suite/nnue/entrainement && cargo build -r --bin binpack
    B=~/echecs_suite/nnue/entrainement/target/release/binpack
    L=~/leela/test80-2024-06-jun-2tb7p.min-v2.v6.binpack
    cd ~/echecs_suite/nnue
    $B texte $L 300000 500 > echantillon_leela.txt
    python3 calibrer_leela.py echantillon_leela.txt --stockfish ~/stockfish --processus 8
    mkdir -p ~/leela/harmonise
    $B harmoniser $L courbe_leela.txt ~/leela/harmonise/donnees_leela.txt 400000000 4
    ./preparer_donnees.sh ~/leela/harmonise <bullet-utils>       # → ~/leela/harmonise/melange.data

Le fichier texte fait environ 80 octets par position (≈ 32 Go pour 400 M ; supprimé après
préparation : 32 octets par position). Essai prévu : 512x8k4 sur nos 800 M + 400 M de Leela
harmonisées, contre 512x8k4 sur nos 800 M seules.


### Premier réseau mixte (25 novembre 2026)
`m410l400-512k4` : 410 M de nos positions + 400 M de Leela (test80-2024-06, harmonisées par la
méthode « résultat », `calibrer_leela.py --methode resultat --echelle 154`), 512x8k4, 60 superbatches.
Validation (notée par Stockfish, donc défavorable à Leela) : 10,60 contre 10,79 pour m328-512k4, avec
une avance qui se creuse au fil de l'entraînement (le m328 plafonne : il a vu chaque position
≈ 18 fois). Match : **+19,6 ± 8,9 Elo**, H1 en 2 632 parties. Les 82 M de nos positions en plus
valent sans doute +5 à +10 : Leela apporterait ≈ +10 à +15. Réseau intégré ; nouveau bench
**9 428 708 nœuds** (référence pour vérifier que la recherche n'a pas changé).

Calibrage (300 000 positions, Stockfish 5 000 nœuds) : la note de Leela prédit mieux le résultat
des parties que celle de Stockfish dans tous les seaux (entropie croisée 0,597 contre 0,621), avec
une échelle de 201 (finales) à 340 (début de partie) contre 100 à 185 pour Stockfish ; les notes
des binpacks sont ≈ 2,5 fois plus grandes que des centipions. Harmoniser sur les notes de Stockfish
(quantiles ou moyenne) les écraserait vers le bas : écarté. Les parties de Leela comptent 63,5 %
de nulles (39 % dans les nôtres).

Erreur de validation encore en baisse à la fin (−0,026 entre 55 et 60) : prévoir 80 superbatches
pour les jeux plus gros. Prochain essai, à 800 M de nos positions : + 400 M et + 800 M de Leela.


### Premier réglage SPSA (26 novembre 2026)
40 000 parties à 8+0.08 (909 itérations de 44 parties, ≈ 15 h), 20 paramètres, réseau m410l400.
Vérification SPRT contre les valeurs d'avant : **+16,3 ± 7,8 Elo**, H1 en 2 960 parties. Nouvelles
valeurs par défaut du moteur (et de départ de spsa_parametres.txt) :

| Paramètre | Avant | Après | | Paramètre | Avant | Après |
|---|---|---|---|---|---|---|
| NnueRfp | 50 | **45** | | LmrBase | 75 | 77 |
| RfpProf | 6 | 6 | | LmrDiv | 225 | **208** |
| FutCalme | 100 | **74** | | LmrHistPlus | 4000 | 3661 |
| FutProf | 5 | **6** | | LmrHistMoins | 1000 | 1028 |
| NnueDelta | 200 | 206 | | LmrRang | 3 | 3 |
| NnueNullDiv | 150 | 143 | | LmrProf | 3 | **2** |
| NulBase | 3 | 3 (3,5 en fin) | | SingProf | 8 | **6** |
| NulPente | 4 | 4 | | SingMarge | 2 | 2 |
| NnueAspiration | 50 | 49 | | CapBonus / CapPlafond / CapPoids | 32 / 1536 / 16 | 34 / 1549 / 15 |

Sens général : plus d'élagage (futilité, RFP) et plus de réduction (LMR plus forte et dès la
profondeur 2), extensions singulières plus tôt — ce qu'un réseau plus précis permet. FutCalme et
NnueRfp descendaient encore en fin de réglage : un second SPSA partant de ces valeurs pourra les
resserrer. Nouveau bench : **6 888 118 nœuds** (les anciennes valeurs passées en options redonnent
exactement 9 428 708).


### Couches cachées (préparation, 27 novembre 2026)
Architectures « …h » : `512x8k4h`, `1024x8k4h`, `1024x8k8h` (entraînement, moteur, outils et tests).
D'après `examples/progression/4_multi_layer.rs` de bullet : accumulateur (seaux de roi factorisés)
→ CReLU → produit des deux moitiés de chaque camp (hl/2 valeurs par camp) → 16 neurones (SCReLU)
→ 32 neurones (SCReLU) → sortie, chaque couche en 8 versions selon le matériel. Fichier :
l0 en 16 bits (× 255), W1 en 8 bits (× 64, ordre [seau × 16 + n][entrée]), b1, W2, b2, W3, b3 en
flottants (6 443 552 octets pour 1024x8k4h). Le moteur reconnaît l'architecture à la taille.

Inférence : produits des moitiés gardés × 255² / 8 en 16 bits, W1 en 16 bits, produits scalaires
vectorisés (pmaddwd), couches suivantes en flottants. Vérifié contre une référence indépendante
en virgule flottante lue directement dans le fichier (core/tests/test_nnue --aleatoire=1024x8k4h) :
écart maximal 0,6 cp ; mises à jour incrémentales identiques au calcul complet. Vitesse (réseau
aléatoire, moteur entier) : ≈ 0,70 M nœuds/s contre 1,3 M pour 1024x8k4, soit ≈ −45 %. Pistes
d'accélération si la couche cachée s'avère utile : sauter les blocs d'entrées nuls (creux après
CReLU × CReLU), W1 en 8 bits avec maddubs (entrées sur 7 bits, comme Stockfish).

À faire sur le serveur avant le grand entraînement :

    ./verifier_architectures.sh donnees/melange.data 1024x8k4h     # bullet et moteur d'accord
    # essai d'apprentissage court (≈ 1 h) : l'erreur de validation doit baisser comme un 512x8k4
    cd entrainement && cargo run -r --features rocm -- ../donnees/melange.data 10 154 0.2 essai-512h 5 512x8k4h


### Couches cachées : premier essai (27 novembre 2026)
Essai court (10 superbatches, mêmes données) : 512x8k4h 11,52 → 11,34, contre 11,41 → 11,20 pour
512x8k4 sans couche cachée : moins bon, et plus lent (512x8k4h ≈ vitesse de 1024x8k4 ; 1024x8k4h
≈ −45 %). Couches cachées mises de côté ; grand entraînement en 1024x8k4. Vérification du format
(verifier_architectures.sh, 500 lots) : écarts bullet/moteur ≤ 3 cp en 1024x8k4h, ≤ 6 cp en
512x8k4h (arrondi de W1 sur 8 bits).

### Nouvelles techniques de recherche (options, désactivées par défaut)
| Option | Paramètres | Principe |
|---|---|---|
| `Ameliore` (1 RFP, 2 LMR, 4 futilité) | `AmRfp` 30, `AmFut` 30 | « improving » : évaluation statique meilleure que 2 demi-coups plus tôt → RFP plus tôt (marge − AmRfp), futilité plus prudente (marge + AmFut × prof) ; sinon LMR d'un niveau de plus. Déjà essayé (RFP+LMR) : −21 Elo avec l'ancien réseau |
| `DoubleExt` | `DoubleMarge` 20, `DoubleMax` 6 | coup singulier de plus de DoubleMarge sous sBeta, hors variation principale : +2 niveaux, au plus DoubleMax fois par branche |
| `HistElag` | `HistElagSeuil` 50, `HistElagProf` 4 | coup calme (non tueur) d'historique < −seuil × prof, à prof ≤ HistElagProf : non cherché. Notre historique, remis à zéro à chaque coup, reste petit : un seuil de 3 000 ne coupait jamais rien |

Bench (prof. 13, défaut 6 888 118) : Ameliore=1 6 476 751 ; =2 6 446 637 ; =4 7 034 656 ; =7
4 683 763 ; DoubleExt=1 6 002 540 ; HistElag=1 (seuil 50) 6 575 624. Lignes SPSA prêtes en
commentaire dans spsa_parametres.txt.


### Leela test79 et correction d'échelle (28 novembre 2026)
test79-2022-05-may-16tb7p.v6-dd.min : 2,28 Md de positions, 1,34 Md gardées par le filtre ; 800 M
converties. Harmonisée « par le résultat » (k de 218 à 292), elle donnait pourtant une erreur de
18,2 avec m410l400 (test80 : 10,2 ; nos données : 10,3). `diag_notes.py` (note du fichier contre
notre moteur à profondeur 1, par seau) : corrélation 0,82 (bonne), mais pente 2,19 contre 0,86 pour
test80 et 0,75 pour nos données — notes ≈ 2,5 fois trop grandes. La méthode « résultat » suppose
qu'un avantage se convertit aussi souvent en gain dans les parties de la source que dans les
nôtres : faux pour test79 (et sans doute pour UHO, aux ouvertures déséquilibrées). Corrigé en
ramenant la pente de chaque seau à celle de nos données (`diag_notes.py --courbe`, puis
`binpack harmoniser-bullet` sur le .data préparé) : erreur **10,19**. Désormais, étalonner toute
nouvelle source sur notre moteur plutôt que sur ses résultats.


### Paramètres ajoutés pour le deuxième SPSA (30 novembre 2026)
Bench inchangé (6 888 118). LMR désormais compté en centièmes de niveau (table × 100) :
`LmrPv`, `LmrTueur`, `LmrHistBonus`, `LmrHistMalus` (100 = un niveau, comme avant) ; coup nul
`NulProfMin` (3) et `NulBonusMax` (2) ; extensions singulières `SingTTMarge` (3) ; extension d'échec
`EchecProf` (2) ; aspiration `AspCroissance` (0 = fenêtre complète après un échec, sinon fenêtre ×
facteur/100 du côté qui a échoué ; jamais testé en match). Avec DoubleMarge et DoubleMax : 30
paramètres. Lancer le SPSA avec le livre 8moves et les doubles extensions :

    PAUSE_GEN=1 OPTIONS="DoubleExt=1 SeeElag=1 Lmp=1" LIVRE=$HOME/echecs_suite/nnue/8moves_v3.pgn \
      ETAT=spsa2_etat.json JOURNAL=resultats_tests/spsa2.log nohup ./spsa.py > spsa2.out 2>&1 &

(SeeElag=1 ajouté le 1er décembre : SPRT +5,2 ± 4,9 sur 6 000 parties, LLR 1,68, et ses trois seuils dans le SPSA ; puis HistGarde, SPRT HistGarde=8 +5,3 ± 4,8 sur 6 000 parties, LLR 1,83, réglé de 2 à 16 : 35 paramètres.)

### Élagages près des feuilles : LMP et SEE (1er décembre 2026)
`branchement.py` montre que l'écart de nœuds avec Stockfish (≈ 20 fois à profondeur égale) se crée
entre les profondeurs 2 et 5 (voir §12 bis). Deux options, désactivées par défaut (bench inchangé,
6 888 118), hors variation principale, hors échec, loin des mats, coups donnant échec épargnés :
- `Lmp=1` : au-delà de `LmpBase + LmpPente/100 × prof²` coups légaux (3 + prof², comme Stockfish),
  les coups calmes restants ne sont plus cherchés, jusqu'à `LmpProf` (6). Ancien essai (tableaux
  fixes, tri bien plus faible) : −27 à −70 Elo.
- `SeeElag=1` : jusqu'à `SeeProf` (6), coupe un coup calme si SEE < −`SeeCalme` × prof² (26) et
  une prise si SEE < −`SeePrise` × prof (185).

Nœuds du bench (12 positions) :

| | p10 | p12 | p14 | p16 |
|---|---|---|---|---|
| normal | 1,44 M | 4,48 M | 19,0 M | 45,6 M |
| Lmp=1 | 0,87 M | 2,40 M | 12,9 M | 29,6 M |
| SeeElag=1 | 1,17 M | 4,25 M | 9,9 M | 61,1 M |
| les deux | 0,74 M | 1,68 M | 6,0 M | 25,7 M |

À juger par SPRT (8moves), séparément puis ensemble ; ce qui ne perd pas entre dans le SPSA.

### Tri des coups calmes et historiques conservés (1er décembre 2026)
SPRT `Lmp=1` (8moves) : −7,4 ± 6,5, H0 après 3 462 parties — l'option reste, désactivée. Le
bench affiche désormais le tri des coups calmes seul (coupures dues à un coup calme : part au
premier coup calme essayé, rang moyen parmi les calmes) : 81,9 % et 0,743 à p13, 86,3 % et 0,547
à p16 — contre 90 % tous coups confondus. C'est ce chiffre qui doit progresser avant de retenter
le LMP.

`HistGarde=N` (0 par défaut = comportement d'avant) : les historiques des coups calmes, des
prises et les contre-coups ne sont plus remis à zéro avant chaque recherche mais multipliés par
N/16 (16 = gardés tels quels) ; remis à zéro à `ucinewgame`. Sans effet sur le bench (chaque
position y est cherchée seule) ; sur 60 coups d'une partie à profondeur 11, `HistGarde=8` :
8,4 M nœuds contre 10,6 M. SPRT `HistGarde=8` (8moves) : +5,3 ± 4,8 sur 6 000 parties (LLR 1,83) ; valeur réglée par le SPSA. Attention : les seuils
LMR d'historique (LmrHistPlus/Moins) ont été réglés pour des historiques remis à zéro.

    LIVRE=$HOME/echecs_suite/nnue/8moves_v3.pgn nohup ./tester.sh hg8 "HistGarde=8" > hg8.out 2>&1 &

### Historique de continuation pour le tri seulement (1er décembre 2026)
`ContTri=1` (désactivé par défaut, bench inchangé) : la note de tri d'un coup calme ajoute
`ContPoids`/16 × (continuation après le coup adverse précédent + après notre coup précédent),
tables [camp][pièce, arrivée précédentes][pièce, arrivée] mises à jour à gravité
(bonus min(`ContBonus` × prof², `ContPlafond`)), conservées avec HistGarde. Contrairement aux
essais ContHist (H0), les réductions LMR n'en tiennent pas compte. Au bench, l'effet sur le tri
des coups calmes est irrégulier (p16 : 86,3 → 90,7 % au premier calme ; p12 et p14 : pas de
gain) — 12 positions, arbres différents : c'est le SPRT qui juge, par-dessus les options retenues :

    LIVRE=$HOME/echecs_suite/nnue/8moves_v3.pgn nohup ./tester.sh cont \
      "ContTri=1 HistGarde=8 SeeElag=1" "HistGarde=8 SeeElag=1" > cont.out 2>&1 &

### Grand entraînement et validation mixte (2 décembre 2026)
`donnees/grand.data` : 4 919 323 812 positions — nos 800 M + ≈ 50 M du second serveur, UHO
1,2 Md, Leela test80 juin 2024 800 M, test80 avril 2024 1,2 Md, test79 800 M (tous corrigés en
échelle). Doublons (`doublons.py`, 50 M positions) : 1,67 % (ouvertures et finales roi + tour
contre roi). Entraînement `1024x8k8`, 400 superbatches (≈ 8 passages), sauvegarde toutes les 10,
≈ 7 min par superbatch (46 h) :

    cargo run -r --features rocm -- ../donnees/grand.data 400 154 0.2 grand-1024k8 10 1024x8k8

Données Leela ajoutées : test80-2024-04 (2,75 Md gardées sur 5,62 Md, dans grand.data) et
test80-2023-06 (3,28 Md sur 6,76 Md, pour le réseau suivant), 1,2 Md de chaque (pas 2),
harmonisées par `courbe_leela.txt` puis corrigées par `diag_notes.py` : pentes 0,83 et 0,81 (nos
données 0,74), facteurs 0,86 à 1,42 (extrêmes dans les seaux 0 et 7 seulement) ; doublons 2,25 %
(sorties du livre d'ouvertures de Leela). `preparer_donnees.sh` : `CONTROLE=0` saute la
vérification ligne à ligne (textes de `binpack`).

`validation_mixte.txt` (référence fixe) : `validation.txt` (≈ 200 000 positions, notées par
Stockfish) + autant des **dernières** positions de juin 2023 corrigé (jamais vues par m410l400 ni
par grand-1024k8), mélangées (`shuf --random-source=<(yes)`). Ne pas entraîner sur la fin de juin
2023. `validation_leela.txt` est en échelle brute de Leela (non harmonisé) : erreur ≈ 26,
inutilisable pour comparer.

### LMP doux : H1 (2 décembre 2026)
`Lmp=1 LmpBase=5 LmpPente=150 LmpProf=3` (limite 5 + 1,5 × prof² coups, seulement aux trois
derniers demi-coups), par-dessus `HistGarde=8 SeeElag=1` : **+10,9 ± 6,1, H1** en 4 388 parties
(la formule de Stockfish, 3 + prof² jusqu'à 6, sans HistGarde : −7,4, H0). Ces valeurs sont
désormais les défauts de LmpBase/LmpPente/LmpProf (Lmp reste à 0 : bench inchangé). Dans le SPSA
avec ses trois paramètres : 38 paramètres, `OPTIONS="DoubleExt=1 SeeElag=1 Lmp=1"`.

### Options actives par défaut (2 décembre 2026)
`DoubleExt=1`, `SeeElag=1`, `Lmp=1` (5 + 1,5 × prof² jusqu'à 3) et `HistGarde=8` sont désormais
les défauts du moteur, pour toutes les versions (UCI, web, Windows, Linux, Android). Les
historiques conservés repartent de zéro à chaque nouvelle partie (`ucinewgame`,
`Game::nouvellePartie`, `echecs_new_game` du web). **Nouveau bench de référence : 3 817 137
nœuds** (6 888 118 avec `DoubleExt=0 SeeElag=0 Lmp=0 HistGarde=0`). Le SPSA n'a plus besoin
d'OPTIONS :

    PAUSE_GEN=1 LIVRE=$HOME/echecs_suite/nnue/8moves_v3.pgn ETAT=spsa2_etat.json \
      JOURNAL=resultats_tests/spsa2.log PARTIES=60000 nohup ./spsa.py > spsa2.out 2>&1 &

### Inférence : mise à jour fusionnée de l'accumulateur (3 décembre 2026)
Le réseau pèse ≈ 32 % des instructions de la recherche (callgrind, bench 10, 512x8k4), dont ≈ 3/4
pour les accumulateurs. Chaque coup y était appliqué en plusieurs passages (copie, puis un par
pièce ajoutée ou retirée) ; `majFusion` fait tout en un seul (coup simple, prise/promotion,
roque). Même chose pour le recalcul par la table Finny (roi qui change de zone) : toutes les
différences appliquées bloc par bloc (64 neurones dans les registres), écrit une seule fois. La
sortie (SCReLU) a une version AVX2 explicite (vpmullw + vpmaddwd), exacte elle aussi, mais le
compilateur la vectorisait déjà presque aussi bien. Bilan (callgrind, bench 9) : instructions du
réseau −21 %, programme −3 % ; le gain réel vient surtout des passages mémoire évités : ≈ +5 à
+10 % de nœuds/s (machine bruitée). Résultat identique : bench 3 817 137, aussi en x86-64
générique. À confirmer sur le serveur en alternant ancien et nouveau binaire.

### Petit réseau pour les positions déséquilibrées (3 décembre 2026)
Mesure (bench 16, matériel pion 100 / pièce 300 / tour 500 / dame 900) : 52 % des évaluations
de la recherche ont un écart de matériel ≥ 4 pions, 39 % ≥ 6 (lignes absurdes, échanges en
cours dans la quiescence). Comme Stockfish, le moteur peut y utiliser un **petit réseau**
(≤ 256 neurones, sans couches cachées) : écart ≥ `PetitSeuil` (600) → petit réseau ; si sa note
est pourtant serrée (|note| < `PetitRetour`, 200), le grand réseau reprend. Le grand réseau n'est
payé que là où sa précision compte : c'est ce qui peut rendre rentable un plus gros réseau
(couches cachées, 1536…).

Le module NNUE gère deux modèles (`Modele`, chacun avec ses accumulateurs, sa table Finny et sa
version) ; sans petit réseau, tout est identique (bench 3 817 137). Petit réseau : intégré par
`integrer_reseau.py --petit fichier.bin 154` (core/engine/nnue_petit.inc, facultatif ;
`--sans-petit` le retire), ou option UCI `EvalFilePetit`, ou `bench 13 EvalFilePetit=…` (le bench
affiche alors la part d'évaluations faites par le petit réseau).

Essai avec echecs256x8k4-m328 comme petit réseau (grand : m410l400) : 27 % des évaluations au
petit réseau, 0,2 % revues par le grand. Entraînement d'un vrai petit réseau sur grand.data :

    cargo run -r --features rocm -- ../donnees/grand.data 100 154 0.2 petit-256k4 10 256x8k4

Test : `./tester.sh petit "EvalFilePetit=…/quantised.bin" ""`, puis seuils par le SPSA
(lignes PetitSeuil / PetitRetour de spsa_parametres.txt, à décommenter une fois intégré).

Variante `PetitToujours=1` : le petit réseau évalue toutes les positions, le grand reprend si
|note| < `PetitRetour` (le petit réseau juge lui-même ce qui est tranché). Au bench 14 avec m328 :
|note du petit| ≥ 200 dans 62 % des évaluations (≥ 400 : 41 %), contre 27 % d'écart de matériel
≥ 6 pions. Coût du réseau estimé (1024 + petit 256 ≈ 4 fois moins cher) : 0,80 avec le filtre
matériel, 0,63 avec PetitToujours et un retour de 200 — mais le petit réseau juge alors seul
les positions de +2 à +6 sans déséquilibre matériel. À trancher par match.

Variante `PetitFenetre=1` (critère de fenêtre) : le petit réseau évalue toutes les positions ;
sa note est gardée si elle est à plus de `PetitMarge` (300) de la fenêtre (alpha, bêta) de la
recherche — la recherche n'a alors besoin que de savoir de quel côté de la fenêtre est la
position —, sinon grand réseau. La recherche transmet sa fenêtre (`evaluateFenetre`, note
statique du nœud et stand-pat de la quiescence ; la note statique n'est pas stockée dans la
table de transposition). Au bench 13 avec m328, part revue par le grand réseau : 54 % (marge
150), 63 % (300), 78 % (500) — contre 73 % avec le filtre matériel et 41 % avec PetitToujours
(retour 200). Plus prudent que PetitToujours : le grand réseau juge toujours là où la recherche
hésite, quel que soit le score de la partie.

### Réseau à deux sorties : « …hr » (3 décembre 2026)
Un seul réseau, deux sorties sur le même accumulateur : la sortie fine (couches cachées 16 → 32)
et une **sortie rapide** (SCReLU de l'accumulateur → 1 neurone par seau, exactement la sortie d'un
réseau sans couches cachées). Entraînées ensemble (`build_custom` de bullet) : erreur = erreur
fine + `ECHECS_POIDS_RAPIDE` (0,5) × erreur rapide ; la première couche apprend à servir les deux.
Dans le moteur, avec la fenêtre de la recherche (`evaluateFenetre`), la note rapide est gardée si
elle est à plus de `RapideMarge` (150) de la fenêtre ; les couches cachées ne sont calculées que
là où la recherche hésite. Un seul accumulateur (contrairement au petit réseau séparé), pas de
problème d'échelle entre deux réseaux.

    cargo run -r --features rocm -- ../donnees/grand.data 400 154 0.2 grand-1024k8hr 10 1024x8k8hr
    ./verifier_architectures.sh donnees/grand.data 1024x8k8hr       # sortie fine bullet = moteur
    RAPIDE_SEUL=1 ./valider.sh validation_mixte.txt grand-1024k8hr 154 0.2   # qualité de la sortie rapide

Options UCI / bench : `RapideFenetre` (1), `RapideMarge` (150), `RapideSeul` (0 ; 1 = sortie rapide
partout). Le bench affiche la part des évaluations gardées par la sortie rapide. Vérifié avec un
réseau aléatoire : sortie rapide seule = réseau 1024x8k8 fait des mêmes poids (même recherche au
nœud près, même erreur de validation) ; sans fenêtre = réseau « h » correspondant. Fichier : celui
des « h », puis lrw (8 × 2 × hl, 16 bits × QB) et lrb (8, 16 bits × QA × QB) ; integrer_reseau.py
reconnaît 512x8k4hr, 512x8k8hr, 1024x8k4hr, 1024x8k8hr.

Point de départ d'un « hr » : la première couche et la sortie d'un réseau simple déjà entraîné de
même taille (grand-1024k8-400 pour un 1024x8k8hr) ; sa sortie devient la sortie rapide, seules
les couches cachées partent de zéro. `depart_hr.py` prépare le fichier (format bullet
optimiser_state/weights.bin : l0w, l0f, l0b, l1w → lrw, l1b → lrb), `ECHECS_DEPART` le charge
avant l'entraînement (`load_weights_from_file` de bullet : seuls ces poids sont remplacés) :

    python3 depart_hr.py entrainement/checkpoints/grand-1024k8-400 depart_hr.bin
    cd entrainement
    ECHECS_DEPART=../depart_hr.bin nohup cargo run -r --features rocm -- ../donnees/grand.data \
        200 154 0.2 grand-1024k8hr 10 1024x8k8hr > ../grand_hr.out 2>&1 &

Cascade avec un réseau « hr » ET un petit réseau : (1) écart de matériel ≥ `PetitSeuil` → petit
réseau, gardé si |note| ≥ `PetitRetour` ; (2) sinon (ou petit désavoué) accumulateur du grand
réseau et sortie rapide, gardée à plus de `RapideMarge` de la fenêtre ; (3) sinon couches cachées.
Coût estimé (petit = 1, accumulateur + sortie rapide 1024 ≈ 4,5, couches cachées ≈ +2,5) :
≈ 4,6 contre 7 pour le grand réseau seul. Repères Stockfish (unités internes, pion ≈ 208) :
petit réseau si |simple_eval| > 962 (≈ 4,6 pions), grand réseau si |note du petit| < 236.
Correction : dans le bench, `EvalFilePetit=` ne recharge plus le réseau intégré par-dessus un
`EvalFile=` donné avant (les matchs, qui passent par les options UCI, n'étaient pas concernés).

`RapideSeuil=N` (> 0) : critère fixe à la place de la fenêtre, comme Stockfish pour son petit
réseau — sortie rapide gardée si |note| ≥ N, quelle que soit la fenêtre (même note pour une même
position). Permet de comparer en match fenêtre et seuil fixe avec le même réseau « hr ». Idée
pour plus tard, gardée en tête : réseau « emboîté » (Matryoshka) 256 → 1024 → 2048 (sortie
simple et sortie à couches cachées), une sortie par tranche, chaque niveau ne calculant que les
neurones qui manquent, avec seuils fixes ou fenêtre.

### Réseau intégré : grand-1024k8-400 (4 décembre 2026)
`nnue/reseaux/echecs1024x8k8-grand400.bin` (1024x8k8, 400 superbatches sur grand.data, 4,92 Md de
positions) remplace m410l400. Validation (validation_mixte.txt) : 9,6x contre 10,68 ; sauvegarde
210 contre m410l400 (même recherche) : +49 ± 14, H1. **Nouveau bench : 3 267 458 nœuds.** Web :
ENGINE_VERSION 7.0, cache echecs-33 (le réseau intégré passe de 3,2 à 12,6 Mo). Prochaines
étapes : SPSA (38 paramètres) avec ce réseau, et grand-1024k8hr en partant de cette sauvegarde.

### Réseau emboîté : « …e » (4 décembre 2026)
Un seul accumulateur, découpé en trois tranches, et trois sorties de plus en plus fines :

| Architecture | Sortie 1 | Sortie 2 | Neurones réservés à la sortie fine | Entrée de la couche cachée (par camp) |
|---|---|---|---|---|
| 1024x8k8e | neurones 0–255 | 0–511 | 512–1023 → 256 paires | 512 SCReLU + 256 paires = 768 |
| 2048x8k8e | 0–255 | 0–1023 | 1024–2047 → 512 paires | 1024 + 512 = 1 536 |
| 3072x8k8e | 0–255 | 0–1023 | 1024–3071 → 1024 paires | 1024 + 1024 = 2 048 |

- Les neurones **partagés** (ceux de la sortie 2) ne sont lus que d'une façon, leur SCReLU, par
  toutes les sorties : pas d'objectifs contradictoires. La sortie fine lit la même SCReLU.
- Les neurones **réservés** ne servent qu'à la sortie fine, multipliés deux à deux (moitié basse ×
  moitié haute, comme les « …h ») : ils peuvent se spécialiser dans les interactions. La paire
  divisant leur nombre par deux, le 3072e donne à la couche cachée autant de valeurs qu'un 2048
  « plein » (2 048 par camp).
- Erreur d'entraînement : fine + `ECHECS_POIDS_SORTIE1` (0,5) × sortie 1 + `ECHECS_POIDS_SORTIE2`
  (0,5) × sortie 2. `ECHECS_DEPART` accepté (poids de même nom et de même taille).
- Moteur : chaque tranche de l'accumulateur a sa propre mise à jour paresseuse (et sa table
  Finny) ; elle n'est calculée que si une évaluation en a besoin. Cascade avec la fenêtre de la
  recherche : sortie 1 gardée à plus de `EmboiteMarge1` (300) de la fenêtre, sinon tranche 2 et
  sortie 2, gardée à plus de `EmboiteMarge2` (150), sinon dernière tranche et couches cachées.
  Seuils fixes à la place : `EmboiteSeuil1` / `EmboiteSeuil2` (> 0, |note| ≥ seuil). Mesures :
  `EmboiteSortie` = 1, 2 ou 3 (cette sortie partout). Le bench affiche la part de chaque sortie.
  Le petit réseau séparé (s'il est chargé) passe avant, comme avec « hr ».
- Fichier : celui des « h » (W1 sur 2 × entrée par camp), puis s1w (8 × 2 × 256, 16 bits × QB),
  s1b (8, × QA × QB), s2w (8 × 2 × t2), s2b. integrer_reseau.py reconnaît 1024/2048/3072 x8k4e et
  x8k8e. Tailles : 12,8 Mo (1024e), 25,6 Mo (2048e), 38,3 Mo (3072e). CACHEE_MAX passe à 3072 :
  pile ≈ 6,7 Mo par fil de recherche.
- Vérifié avec des réseaux aléatoires (`core/tests/test_nnue --aleatoire=1024x8k8e`, 2048x8k4e,
  3072x8k8e) : les trois sorties concordent avec une référence en virgule flottante lue
  directement dans le fichier (écart ≤ 1 cp), et le calcul paresseux par tranche (sortie imposée
  au hasard à chaque position) donne exactement le calcul complet. Réseau actuel : bench
  inchangé (3 267 458 nœuds), vitesse identique.

Avant le premier vrai entraînement (sur le serveur, carte graphique nécessaire) :

    ./verifier_architectures.sh donnees/grand.data 1024x8k8e 2048x8k8e 3072x8k8e
    cd entrainement
    nohup cargo run -r --features rocm -- ../donnees/grand.data 200 154 0.2 emb-1024k8 10 1024x8k8e \
        > ../emb1024.out 2>&1 &
    cd .. && ./valider.sh validation_mixte.txt emb-1024k8 154 0.2          # sortie fine
    SORTIE=1 ./valider.sh validation_mixte.txt emb-1024k8 154 0.2          # sortie 1 (256)
    SORTIE=2 ./valider.sh validation_mixte.txt emb-1024k8 154 0.2          # sortie 2 (512)

### Première couche cachée creuse (4 décembre 2026)
Mesuré sur grand-1024k8-400 (positions de parties aléatoires) : **83 % des neurones de
l'accumulateur sont nuls après CReLU**. Pour la couche cachée, cela ne laisse que **6 %** de paires
d'entrées non nulles pour un 1024h (produit nul dès qu'un des deux neurones l'est) et **22 %**
pour un 1024e (sa partie SCReLU est moins creuse que les produits).

La première couche cachée ne parcourt donc plus que les paires d'entrées non nulles (comme le
find_nnz de Stockfish) : poids rangés par paire d'entrées ([seau][paire][neurone][2], 64 octets
par paire), repérage des paires non nulles par comparaison AVX2 (8 paires à la fois), puis deux
pmaddwd par paire. Version générique sans AVX2. Sommes entières : résultat identique au bit près
(mêmes sommes de contrôle sur tous les réseaux de test, tests de test_nnue inchangés).
Instructions de la couche cachée (2048e, valgrind) : 1,73 → 0,76 milliard. Le gain en temps se
mesure sur le serveur avec le bench et un vrai réseau « hr » ou « e » (ici, machine à 2 cœurs
partagés : chronométrage trop bruité pour conclure).

### Reprise d'un entraînement (5 décembre 2026)
`ECHECS_REPRISE=checkpoints/<nom>-<N>` reprend à la sauvegarde N : poids et état d'AdamW (moments),
au superbatch N + 1, avec le nombre total de superbatches donné en argument. Bullet saute les
positions déjà vues ; le taux d'apprentissage suit le plan complet (baisses à 45 % et 90 % du
nouveau total). Sert à reprendre après une coupure, ou à prolonger : le 1024e lancé pour 200
superbatches (baisses à 90 et 180) est prolongé à 400 depuis la sauvegarde 40, avant toute baisse :

    pkill -f "emb-1024k8"
    cp -r checkpoints/emb-1024k8-40 checkpoints/reprise-emb-40     # à l'abri des réécritures
    ECHECS_REPRISE=checkpoints/reprise-emb-40 ECHECS_REPRISE_DEPUIS=40 nohup cargo run -r --features rocm -- \
        ../donnees/grand.data 400 154 0.2 emb-1024k8 10 1024x8k8e > ../emb1024.out 2>&1 &

Mêmes données, même architecture et même nom qu'à l'origine. On ne peut pas prolonger un
entraînement dont le taux a déjà baissé sans recréer un plan cohérent.

### Couche cachée : repérage sans branchement, poids 8 bits (5 décembre 2026)
Profil (valgrind) avec un vrai réseau emboîté (emb-1024k8-50, sortie fine partout) : environ
4 900 instructions par évaluation fine, dont la plus grosse part dans le repérage des paires non
nulles (boucle bit par bit). Le réseau est creux : 14 % des neurones partagés et 6 % des produits
non nuls, soit environ 21 % des paires d'entrées.
- Repérage par table (comme find_nnz de Stockfish) : 8 rangs écrits d'un coup, sans branchement.
- Accumulation de deux paires à la fois (quatre accumulateurs).
- Deuxième couche en flottants transposée : les 32 neurones avancent ensemble (même ordre
  d'opérations pour chaque neurone : résultat identique).
- Poids de la première couche cachée gardés en 8 bits (tels que bullet les écrit), étendus à
  16 bits au chargement : 196 Ko au lieu de 393 Ko pour un 1024e.
Résultats identiques au bit près (mêmes nœuds au bench, tests de test_nnue). Vitesse ici (bench 12,
meilleur de 3, réseau actuel ≈ 1,10 M nœuds/s) : sortie fine 576 k → 831 k (0,53 → 0,76 du réseau
actuel) ; cascade 300/150 688 k → 953 k. Marges plus serrées (une mesure chacune) : 200/100 1,00 M
(40 % des évaluations à la couche cachée) ; 150/75 1,35 M (30 %) ; 100/50 1,70 M (24 %). Le bon
réglage entre vitesse et précision se cherche par SPRT / SPSA.

### Réseau emboîté : lien direct de la sortie 2 vers la sortie fine (5 décembre 2026)
Constat (emb-1024k8-50) : la sortie fine plafonnait vers ±200 à 600 cp dans les positions
déséquilibrées (dame de plus : sortie 1 800, sortie 2 783, fine 228 ; grand-1024k8-400 : 965 ; dame
et tour de plus : fine 228 aussi). Toute la note passait par 16 neurones saturés. Stockfish
additionne pour cela un terme direct (PSQT) à la sortie de ses couches cachées.
Désormais **sortie fine = sortie 2 + couches cachées** (entraînement et moteur) : la sortie 2 porte
la note sans limite de grandeur, les couches cachées n'apprennent que la correction. Même format de
fichier : les emboîtés plus anciens se lisent avec `EmboiteDirect=0` (moteur) ou `DIRECT=0`
(valider.sh). Vérifié : test_nnue (écart ≤ 1,6 cp avec la référence, qui ajoute la sortie 2) ;
anciens réseaux avec EmboiteDirect=0 : mêmes nœuds qu'avant.

Mesure pour calibrer les marges : `bench 12 EvalFile=… EmboiteSortie=3 EmboiteMesure=1` calcule
les trois sorties à chaque évaluation et affiche (1) les quantiles de |sortie 1 ou 2 − fine| par
seau de matériel et par grandeur de note, (2) pour chaque marge (0 à 600), la part des évaluations
avec fenêtre qu'une sortie rapide réglerait et la part de ces décisions fausses (sortie fine de
l'autre côté de la borne), séparément pour les fenêtres proches de l'égalité (|bornes| < 300) et
les autres. emb-1024k8-50 (sans lien direct), fenêtres proches de l'égalité, sortie 1 : marge 50 →
70 % réglées, 0,84 % fausses ; 100 → 55 %, 0,26 % ; 150 → 44 %, 0,19 %. Fenêtres éloignées :
≈ 50 % fausses à toute marge (plafond de la sortie fine).

Reprise de l'entraînement en cours avec le lien direct (mêmes poids, nouveau calcul) :

    pkill -f "emb-1024k8"
    ./verifier_architectures.sh donnees/grand.data 1024x8k8e          # depuis nnue/
    cp -r entrainement/checkpoints/emb-1024k8-60 entrainement/checkpoints/reprise-emb-60
    cd entrainement && ECHECS_REPRISE=checkpoints/reprise-emb-60 nohup cargo run -r --features rocm -- \
        ../donnees/grand.data 400 154 0.2 emb-1024k8 10 1024x8k8e > ../emb1024.out 2>&1 &

Valider les sauvegardes d'avant la reprise avec DIRECT=0.

### Réseau emboîté 1536e (5 décembre 2026)
`1536x8k8e` : sortie 1 sur les neurones 0–255, sortie 2 sur 0–1023 (l'équivalent du réseau actuel
1024x8k8, au même coût), sortie fine = sortie 2 + couches cachées, qui lisent 1 024 SCReLU + 256
paires (neurones 1024–1535) par camp. Contrairement au 1024e (dont la sortie 2 n'a que 512
neurones), la sortie fine part du niveau du réseau actuel et le corrige. Tranches de 256, 768 et
512 neurones ; 19,3 Mo. Vérifié avec test_nnue (1536x8k8e, 1536x8k4e : écart ≤ 1,6 cp avec la
référence, incrémental identique au complet, AVX2 et générique).

    ./verifier_architectures.sh donnees/grand.data 1536x8k8e
    cd entrainement && nohup cargo run -r --features rocm -- ../donnees/grand.data 400 154 0.2 \
        emb-1536k8 10 1536x8k8e > ../emb1536.out 2>&1 &

### Réseau emboîté linéaire « …el » (5 décembre 2026)
`1536x8k8el` (aussi 1024, 2048, 3072 ; k4 ou k8) : mêmes tranches et sorties 1 (256) et 2 (1024)
que le 1536e, mais la sortie 3 est une simple couche (SCReLU) sur les 1 536 neurones, sans couches
cachées. Sert à mesurer, à taille égale, ce qu'apportent les couches cachées (1536x8k8el contre
1536x8k8e) ; plus rapide à entraîner et à évaluer, ne plafonne pas. Fichier : l0w, l0b, puis s1, s2,
s3 au format d'une sortie simple. Moteur : cascade identique (EmboiteMarge1/2, EmboiteSortie,
EmboiteMesure). Les sorties simples additionnent désormais en 64 bits par blocs de 1 024 neurones
(sans débordement possible jusqu'à 3 072). Vérifié : test_nnue 1024/1536/2048 x8k8el, 3072x8k4el
(écart ≤ 1 cp, incrémental identique au complet, AVX2 et générique) ; réseau actuel : bench inchangé.

    ./verifier_architectures.sh donnees/grand.data 1536x8k8el
    cd entrainement && nohup cargo run -r --features rocm -- ../donnees/grand.data 400 154 0.2 \
        emb-1536k8l 10 1536x8k8el > ../emb1536l.out 2>&1 &

### Cascade : marge proportionnelle et SPSA de l'emboîté (5 décembre 2026)
Une sortie rapide est gardée si sa note est au-delà de la borne de la fenêtre d'au moins
`EmboiteMarge1` + `EmboitePente1` × |borne| / 100 (de même pour la sortie 2 avec Marge2 / Pente2 ;
pentes en %, 0 par défaut = marge fixe). Raison : les écarts entre sorties grossissent avec |note|.
Mesures de emb-1024k8-70 (bench 12, EmboiteSortie=3 EmboiteMesure=1) :
- fenêtres proches de l'égalité, sortie 1 : marge 50 → 72 % réglées, 0,75 % fausses ; 100 → 54 %,
  0,10 % ; 150 → 42 %, 0,04 %. Sortie 2 : marge 25 → 0,59 % ; 50 → 0,06 %.
- fenêtres au-delà de ±300 : sortie 1, marge 100 → 2,5 % fausses ; 150 → 0,6 % ; 200 → 0,04 %.
- vitesse (réseau actuel ≈ 0,98 M nœuds/s) : marges 100 / 50 ≈ 1,15 M (26 % des évaluations à la
  couche cachée) ; 300 / 150 ≈ 0,82 M ; sortie fine seule ≈ 0,65 M.

SPSA de la cascade et des élagages (spsa_emboite.txt : marges de la cascade, RFP, futilité,
LMP, LMR, delta, aspiration, SEE). Une évaluation moins chère loin de la fenêtre peut justifier
d'élaguer moins : le SPSA règle les deux ensemble.

    PARAMS=spsa_emboite.txt OPTIONS="EvalFile=$HOME/…/quantised.bin" ETAT=spsa_emb_etat.json \
    JOURNAL=resultats_tests/spsa_emb.log PARTIES=20000 nohup python3 spsa.py > spsa_emb.out 2>&1 &

SPRT contre le réseau actuel (A : réseau intégré ; B : réseau emboîté et sa cascade) :

    ./tester.sh emb100 "EvalFile=$HOME/…/quantised.bin EmboiteMarge1=100 EmboiteMarge2=50" ""

### Emboîté « e2 » : couches cachées à la manière de Stockfish (5 décembre 2026)
`1536x8k8e2` (et 1024 / 2048 / 3072, k4 ou k8) : comme « …e », avec deux changements repris de
Stockfish dans les couches cachées : (1) la deuxième couche (32 neurones) reçoit, pour chacun des 15
premiers neurones de la première, x² (SCReLU) ET x (CReLU), soit 30 entrées : chaque neurone peut
combiner a·x + b·x² (réponse proportionnelle, accélérée, ou qui sature) ; (2) le 16ᵉ neurone de la
première couche, avant activation, s'ajoute directement à la sortie fine (raccourci qui évite la
saturation de la deuxième couche). Coût : 512 multiplications de plus par évaluation fine.
Sortie fine = sortie 2 + couches cachées + raccourci. Fichier : celui du « …e », avec W2 sur 30
entrées. Vérifié : test_nnue 1024/1536 x8k8e2, 3072x8k4e2 (écart ≤ 1,7 cp, incrémental identique au
complet, AVX2 et générique) ; réseau actuel et emb-1024k8-70 : mêmes nœuds qu'avant.

    ./verifier_architectures.sh donnees/grand.data 1536x8k8e2
    cd entrainement && nohup cargo run -r --features rocm -- ../donnees/grand.data 400 154 0.2 \
        emb-1536k8v2 10 1536x8k8e2 > ../emb1536v2.out 2>&1 &

### Couche cachée : produits et repérage fusionnés (5 décembre 2026)
AVX2 : produits calculés en 16 bits (x ≤ 255, x × y ≤ 65 025, 16 valeurs par instruction) et paires
non nulles repérées dans le même registre (preparerCamp), puis accumulation (accumulerCamp).
Résultat identique (mêmes nœuds au bench, test_nnue). emb-1024k8-70, sortie fine partout :
couches cachées 5 410 → 5 160 instructions par évaluation (−5 %).
Constat du profil : dans les positions de la recherche, environ 60 % des paires d'entrées de la
couche cachée sont non nulles (contre 26 % mesurés sur des positions de parties aléatoires avec
emb-1024k8-50) : l'essentiel du coût est la multiplication elle-même, plus le repérage des zéros.
Leviers restants : entrées 8 bits (maddubs, comme Stockfish : environ deux fois moins de travail,
mais perte de précision), ou moins d'entrées pour la couche cachée (architecture), ou la cascade.

Mise à jour (5 décembre 2026) : la première couche cachée des « e2 » ne relit plus que les 256
premiers neurones (SCReLU) et les paires réservées ; les autres neurones partagés n'entrent dans la
sortie fine que par la sortie 2 (lien direct). Entrées par camp : 512 (1024e2, 1536e2), 768
(2048e2), 1 280 (3072e2), au lieu de 768 / 1 280 / 1 536 / 2 048 : couche cachée 2 à 2,5 fois
moins chère. Vérifié : test_nnue 1024/1536/3072 x8k8e2, 2048x8k4e2 (AVX2 et générique).

### Emboîtés réglables : « …e2-t1-t2-r » (5 décembre 2026)
Pour les emboîtés à couches cachées (« e » et « e2 ») : `1536x8k8e2-t1-t2-r`
- t1 : neurones de la sortie 1 (256 ou 512) ;
- t2 : neurones de la sortie 2 (512 ou 1024, t2 > t1) ; t2 = t1 = 512 : **deux niveaux** (sortie 1,
  puis sortie fine = sortie 1 + couches cachées, sans sortie 2) ;
- r : neurones partagés relus (SCReLU) par la couche cachée (256, 512 ou 1024, r ≤ t2) ; les paires
  viennent toujours des neurones [t2, cachee).
Défaut (sans suffixe) : t1 = 256, t2 = 512 (1024e) ou 1024, r = t2 (« e ») ou t1 (« e2 »).
Exemples : `1536x8k8e2` (option A : 256 → 1024 → 1536, couche cachée sur 256 + 256 paires),
`1536x8k8e2-256-512-512` (option B : 256 → 512 → 1536, 512 + 512 paires),
`1536x8k8e2-512-512-512` (deux niveaux : 512 → 1536, 512 + 512 paires),
`1536x8k8e2-256-1024-512` (option A, couche cachée sur 512 + 256 paires).
Le moteur reconnaît la configuration à la taille du fichier : 136 configurations emboîtées, toutes
de tailles distinctes entre elles et des autres architectures (taille ambiguë refusée au
chargement). La forme à deux niveaux n'existe qu'avec t1 = 512 (sinon confusion de taille).
Moteur : dimensions de la couche cachée lues à l'exécution (+2,4 % d'instructions sur la couche
cachée, +0,5 % au total) ; tranches jusqu'à 2 560 neurones. Vérifié : test_nnue sur les exemples
ci-dessus et 2048x8k8e-256-512-256, 3072x8k8e2-512-512-512, 1024x8k4e2-512-512-256 (AVX2 et
générique) ; réseau actuel et emb-1024k8-70 : mêmes nœuds qu'avant.
Analyse de emb-1024k8-70 (usage des entrées de la couche cachée, 1 500 positions) : partagés 0–255 :
51 % de la contribution, retrait = 20 cp ; partagés 256–511 : 21 %, retrait = 15 cp ; paires :
28 %, retrait = 31 cp (les plus utiles par entrée).

Comparaison des options sur un entraînement court (100 superbatches chacune, même données) :

    for a in 1536x8k8e2 1536x8k8e2-256-512-512 1536x8k8e2-512-512-512; do
        ./verifier_architectures.sh donnees/grand.data $a
        (cd entrainement && cargo run -r --features rocm -- ../donnees/grand.data 100 154 0.2 court-$a 10 $a)
        ./valider.sh validation_mixte.txt court-$a 154 0.2
    done

### SPSA du 5 décembre 2026 intégré
38 paramètres, 60 000 parties (spsa2.log). SPRT des valeurs trouvées contre les anciens défauts
(8+0,08, 8moves) : **+31,0 ± 11,1 Elo, H1 en 1 596 parties** (422 victoires, 280 défaites,
894 nulles). Principaux changements : coup nul dès la profondeur 1 (NulProfMin 3 → 1), réduction
du coup nul plus forte (NulBonusMax 2 → 3), extensions singulières dès la profondeur 4 (SingProf
6 → 4, SingMarge 2 → 1, SingTTMarge 3 → 2), extension des échecs dès la profondeur 1 (EchecProf
2 → 1), fenêtre d'aspiration élargie progressivement (AspCroissance 0 → 191), LMR plus forte en
général (LmrBase 77 → 72, LmrRang 3 → 2) mais plus prudente sur les nœuds PV (LmrPv 100 → 110),
LMP moins agressif (LmpBase 5 → 7), SEE et futilité un peu plus agressives (SeeCalme 26 → 22,
SeePrise 185 → 172, FutCalme 74 → 69). Défauts du moteur et points de départ de
spsa_parametres.txt et spsa_emboite.txt mis à jour. **Nouveau bench : 4 199 753 nœuds.**
Web : ENGINE_VERSION 7.1, cache echecs-34.

### Couche cachée sur les paires seules (r = 0, 5 décembre 2026)
Dernier nombre de l'architecture à 0 (`1024x8k8e-256-512-0`, `1536x8k8e2-256-512-0`…) : la couche
cachée ne lit plus la SCReLU des neurones partagés, seulement les produits par paires des neurones
réservés [t2, hl), comme Stockfish (toute son entrée est faite de paires). Les neurones partagés
arrivent quand même à la sortie fine, linéairement, par la sortie 2 (lien direct). Coût de la couche
cachée proportionnel à ses entrées : 1024e 768 → 256 par camp (÷ 3) ; 1536e2-256-512-0 : 512 par
camp (moins que 256-1024-512 : 768). Mesure de départ (perf, instructions par nœud, emb-1024k8-110) :
actuel 6 346 ; sortie 1 4 774 ; sortie 2 5 587 ; fine 10 377 ; cascade 100/50 6 610.
Vérifié : test_nnue (e et e2, k4 et k8, AVX2 et générique ; ≤ 1,6 cp de la référence), tailles toutes
distinctes (226 architectures, au moins 528 octets d'écart), bench inchangé (4 199 753).

### Tranches additives « c » (5 décembre 2026)
Architecture plus simple que « e » / « e2 » : **chaque neurone sert un seul niveau, et chaque niveau
ajoute une correction au précédent** (premier coup d'œil, regard plus attentif, puis interactions) :

    neurones :  [ T1 ] [ T2 ] [ T3 ]
    sortie 1    = linéaire(SCReLU(T1))
    sortie 2    = sortie 1 + linéaire(SCReLU(T2))          (la sortie 1 n'est pas recalculée)
    sortie fine = sortie 2 + couches cachées « e2 » sur les paires de T3 seules

Nom : `{taille}x8k{4|8}c-T1-T2-T3`, T1 + T2 + T3 = taille. T1 = 256 (la taille du fichier ne
distingue que T1 + T2 : 256-512-X et 512-256-X seraient confondus) ; T2 ∈ {256, 512, 768, 1024} ;
T3 ∈ {256, 512, 768, 1024, 1536, 2048}. Exclu : 2048x8k4c-256-1024-768 (même taille que
1024x8k8e-256-512-256). Exemples :

| Nom | T1 | T2 | T3 (paires) | Idée |
|---|---|---|---|---|
| `1536x8k8c-256-768-512`  | 256 | 768 | 512 → 256 | sortie 2 forte, petite correction |
| `1536x8k8c-256-256-1024` | 256 | 256 | 1024 → 512 | sortie 2 moyenne, grosse correction (Stockfish) |

Erreur d'entraînement : fine + 0,5 × sortie 2 + 1/3 × sortie 1 (défaut pour « c » ; ECHECS_POIDS_SORTIE1/2
pour changer). Mêmes options de cascade que « e » (EmboiteMarge1/2, EmboitePente1/2, EmboiteSortie, EmboiteMesure).
Moteur : sortie 2 = somme brute de la sortie 1 et de la tranche 2, mise à l'échelle une fois.
Vérifié : test_nnue (k4 et k8, 1024 à 3072, AVX2 et générique, sorties imposées au hasard ;
≤ 1,6 cp de la référence), 229 architectures de tailles distinctes (≥ 528 octets), bench inchangé.
Aussi : « e »/« e2 » à deux niveaux n'acceptent plus r = 0 (taille identique à c-256-256-X).

Option `ECHECS_SEPARE=1` (« c » seulement) : gradient coupé entre les niveaux (`detach` de bullet).
La sortie 1 n'apprend que par son erreur, la tranche 2 que par l'erreur de la sortie 2 (le résidu
de la sortie 1), la tranche 3 et les couches cachées que par l'erreur fine (le résidu de la sortie
2) : comme trois entraînements successifs, en une seule passe. Chaque sortie est la meilleure
possible seule (cascade fiable) ; la sortie fine perd un peu. Avec Adam, les poids
ECHECS_POIDS_SORTIE1/2 n'ont alors presque plus d'effet (chaque groupe de poids n'a qu'une erreur).
Possible à une reprise (mêmes poids). Mesure du 6 décembre (c1536-40, poids 1/3 et 0,5, sans
l'option) : fenêtres proches, marge 100, décisions fausses 1,18 % (sortie 1) ; marge 50, 1,20 %
(sortie 2), contre 0,10 % et 0,06 % pour le 1024e au checkpoint 70.

### Entraînement par étapes (ECHECS_ETAPE, 6 décembre 2026)
Pour les tranches additives « c », chaque niveau entraîné seul, les précédents **figés** (première
couche découpée en trois tenseurs t1, t2, t3 avec leurs factorisations ; tranches figées : gradient
coupé et décroissance des poids nulle). Même architecture en argument aux trois étapes :

    cd entrainement
    A=1536x8k8c-256-768-512
    ECHECS_ETAPE=1 cargo run -r --features rocm -- ../donnees/complet.data 200 154 0.2 etage1 10 $A
    ECHECS_ETAPE=2 ECHECS_DEPART=checkpoints/etage1-200/optimiser_state/weights.bin \
        cargo run -r --features rocm -- ../donnees/complet.data 300 154 0.2 etage2 10 $A
    ECHECS_ETAPE=3 ECHECS_DEPART=checkpoints/etage2-300/optimiser_state/weights.bin \
        cargo run -r --features rocm -- ../donnees/complet.data 400 154 0.2 etage3 10 $A

- Étape 1 : tranche 1 + sortie 1 ; enregistrée comme un réseau linéaire 256x8k8 (validable tel quel).
- Étape 2 : tranche 2 + sortie 2 sur le résidu de la sortie 1 ; enregistrée comme un réseau
  linéaire (256 + T2)x8k8 (sorties fusionnées) : sa validation est celle de la sortie 2.
- Étape 3 : tranche 3 + couches cachées sur le résidu de la sortie 2 ; format « c » habituel.
Les étapes 1 et 2 ne dépendent pas de T3 : réutilisables pour 1536c, 2048c, 3072c de même T2.
Vérification (carte graphique) : `./verifier_architectures.sh donnees/… etapes:1536x8k8c-256-768-512`
(trois mini-entraînements enchaînés, chacun comparé au moteur).
Motivation : en séparé simultané (ECHECS_SEPARE=1), chaque niveau poursuit une cible qui bouge
(c1536 checkpoints 50 et 60 : sortie fine 10,87 puis 10,76 contre 10,45 au 40 en conjoint).

### Gel progressif (ECHECS_PROGRESSIF, 6 décembre 2026)
Idée : que le taux d'apprentissage baisse d'abord pour le niveau 1, puis pour le 2, enfin pour le
3 (comme FreezeOut, Brock et al. 2017). La sortie 1, grande en valeur absolue, cesse de bouger, et
les corrections suivantes apprennent sur une cible fixe ; tant qu'elle apprend encore, l'erreur
conjointe laisse la sortie fine l'influencer.

- **bullet est désormais une copie locale** (`nnue/bullet`, révision 5d70177) avec une seule
  modification : `AdamWParams::lr_mult` (multiplicateur du taux par poids, 0 = figé), dans
  `crates/trainer/src/optimiser/adam.rs`. `entrainement/Cargo.toml` pointe dessus (recompilation
  complète au premier lancement).
- `ECHECS_PROGRESSIF=1` (« c » seulement) : première couche en trois tenseurs t1, t2, t3, tous
  libres ; erreur conjointe fine + 0,5 × sortie 2 + ⅓ × sortie 1 (ECHECS_POIDS_SORTIE1/2), ou
  séparée avec ECHECS_SEPARE=1. Format enregistré : « c » habituel.
- `ECHECS_LR_NIVEAUX="a,b,c"` : multiplicateurs des niveaux 1, 2, 3 (le 3 comprend les couches
  cachées) ; défaut 1,1,1. Fixés au lancement : on les change par reprise (ECHECS_REPRISE).
  La baisse générale (StepLR, 45 % et 90 %) s'y ajoute.
- Partir d'un checkpoint « c » ordinaire : `python3 decouper_poids.py
  entrainement/checkpoints/c1536-40/optimiser_state/weights.bin 256 768 512 c1536-40-decoupe.bin`, puis
  `ECHECS_DEPART=../c1536-40-decoupe.bin ECHECS_DEBUT=41` (poids seuls, moments d'Adam remis à
  zéro ; ECHECS_DEBUT fait repartir au superbatch 41, le plan du taux restant celui de l'original).
- Vérification : `./verifier_architectures.sh donnees/… progressif:1536x8k8c-256-768-512`
  (comparaison avec le moteur, puis contrôle que le niveau 1 au taux 0 ne bouge pas d'un bit).

Exemple de plan (400 superbatches, reprises aux checkpoints indiqués) :

    ECHECS_PROGRESSIF=1 ECHECS_DEPART=../c1536-40-decoupe.bin ECHECS_DEBUT=41 ECHECS_LR_NIVEAUX="1,1,1" … 400 … p1536 …  # jusqu'à 80
    ECHECS_PROGRESSIF=1 ECHECS_REPRISE=checkpoints/p1536-80  ECHECS_LR_NIVEAUX="0.1,1,1"  …               # jusqu'à 120
    ECHECS_PROGRESSIF=1 ECHECS_REPRISE=checkpoints/p1536-120 ECHECS_LR_NIVEAUX="0.01,0.1,1" …            # ensuite
Automatique : `nohup ./paliers.sh > paliers.out 2>&1 &` attend chaque checkpoint de palier
(défaut : 80 → 0.1,1,1 ; 120 → 0.01,0.1,1), arrête l'entraînement et le relance en reprise avec les
multiplicateurs suivants (journaux ../p1536-80.out, ../p1536-120.out).

### Marge relative de la cascade (EmboiteRelatif1/2, 6 décembre 2026)
Mesure sur p1536-70 (`EmboiteMesure=1`, tableau « Ecarts ») : l'écart sortie 1 / sortie fine
grandit avec |note| (quantile 99 % : 104 cp sous |note| 100, 216 sous 300, 392 sous 700, 536
au-delà ; sortie 2 : 68, 184, 366, 546). Une marge fixe garde les notes lointaines, dont l'erreur
dépasse la marge : c'est le « plancher » de décisions fausses (≈ 0,3 % entre les marges 150 et
300). Option : la sortie k est gardée si elle dépasse la borne d'au moins
`EmboiteMargek + EmboiteRelatifk × |note| / 100` (en plus de la pente sur |borne|, qui reste).
`EmboiteMesure=1` affiche maintenant, pour chaque sortie et zone de fenêtre, la part gardée et les
décisions fausses pour R = 0, 25, 50, 75 % et des marges de 0 à 300 : choisir le couple (M, R)
qui garde le plus à taux d'erreur donné. Paramètres ajoutés à spsa_emboite.txt (départ 30 %).

Cascade (6 décembre 2026) : la somme brute de la sortie 1 est gardée et réutilisée par la sortie 2
des tranches additives (qui n'ajoute plus que la tranche 2), au lieu d'être recalculée. Résultats
identiques au bit près (bench d'un réseau « c » aléatoire : mêmes nœuds, même répartition), bench
4 199 753 inchangé ; gain attendu ≈ 100 à 150 instructions par sortie 2 calculée.

### Linéaires larges 1536 et 2048 (7 décembre 2026)
`1536x8k4`, `1536x8k8`, `2048x8k4`, `2048x8k8` sans suffixe : réseau linéaire simple (comme
1024x8k8), maintenant accepté par l'entraînement, le moteur (chargerSimple) et integrer_reseau.py
(233 architectures de tailles distinctes). test_nnue --aleatoire=2048x8k8 : incrémental identique au
calcul complet. Vitesse (réseaux aléatoires, machine de développement, un cœur) : 1024 1,27 M
nœuds/s ; 1536 1,10 M (0,87) ; 2048 0,88 M (0,69). Contexte : au checkpoint 220 du 1536c, la
correction non linéaire ne valait que +15,5 ± 8 Elo à nœuds égaux (H1) pour 0,68 de validation,
contre ≈ 120 Elo par unité de validation pour les progrès de la partie linéaire.

### Cascade linéaire construite après coup (construire_cascade, 7 décembre 2026)
À partir d'un réseau linéaire simple DÉJÀ entraîné, sans réentraînement : neurones rangés par
importance (variance de leur contribution à la sortie ; une permutation ne change pas le réseau),
puis deux petites sorties ajustées par moindres carrés sur les t1 = 256 et t2 = 512 (1024) ou 1024
(1536, 2048) premiers neurones, pour imiter la sortie complète. Écrit un fichier « el » : la sortie
complète est exactement l'originale (contrôlé), la cascade du moteur s'applique telle quelle.

    g++ -std=c++17 -O3 -march=native -o construire_cascade construire_cascade.cpp \
        ../core/engine/{bitboard,magic,board,movegen,zobrist,eval,search,book,nnue}.cpp
    head -c 6400000 donnees/complet.data | python3 lire_bullet.py --texte 200000 > pos_cascade.txt
    ./construire_cascade reseaux/echecs1024x8k8-grand400.bin pos_cascade.txt reseaux/cascade1024.bin 200000

Moteur : nnue::activationsGrand (accumulateurs complets du grand réseau). Essai sur le réseau actuel
(40 000 positions de parties aléatoires, peu représentatives) : 85 % de la variance des contributions
portée par les 256 premiers neurones, 94 % par les 512 premiers ; avec EmboiteSortie=3, recherche
identique au réseau d'origine (mêmes nœuds).


### Recherche : pistes tirées de la comparaison avec Stockfish (8 décembre 2026)
`comparer_notes.py --reference resultat` sur 20 000 positions de parties de Leela (erreur calibrée,
prédiction du résultat) : à 100 nœuds GrandRoque 70,8 contre Stockfish 76,9 (notre évaluation
n'est pas en retard) ; à 1 000 nœuds 67,0 contre 65,5 ; Stockfish à 5 000 nœuds (61,4) égale
GrandRoque à 100 000 (61,6). L'écart vient surtout de la recherche. Quatre options, désactivées par
défaut (bench inchangé, 4 199 753) :

| Option | Paramètres | Principe | Bench (prof. 13) |
|---|---|---|---|
| `QsEchec=1` (2 : au plus 2 parades calmes, comme Stockfish ; bench 4 483 918) | | quiescence en échec : toutes les parades, pas de stand pat, mat détecté (avant : stand pat même en échec ; Dxf7# du coup du berger noté −86 à profondeur 1, mat avec l'option) | 5 553 883 |
| `CutNode` (1 LMR, 2 IIR, 3 les deux) | `CutLmr` 150, `CutIirProf` 7 | nœuds « cut » (coupure attendue, propagation comme Stockfish) : LMR de CutLmr centièmes de plus ; sans coup de table et prof ≥ CutIirProf, un niveau de moins | 4 537 393 / 4 435 245 / 4 290 055 |
| `EvalTT=1` | | RFP, coup nul, ProbCut et futilité sur la note de table quand elle borne mieux l'évaluation | 4 455 827 |
| `PvTT=1` | | pas de coupure par la table sur la variation principale | 4 838 186 |

Le nombre de nœuds à profondeur fixe ne dit pas si c'est mieux : tester en SPRT, à la pendule,
une option à la fois, en commençant par QsEchec :

```bash
PAUSE_GEN=1 ./tester.sh qsechec "QsEchec=1"
PAUSE_GEN=1 ./tester.sh cutnode3 "CutNode=3"
PAUSE_GEN=1 ./tester.sh evaltt "EvalTT=1"
PAUSE_GEN=1 ./tester.sh pvtt "PvTT=1"
```

`QsEchec=1` : −20 ± 16 Elo après 678 parties (+32 % de nœuds à profondeur fixe : toutes les
parades calmes cherchées). Arrêté ; remplacé par `QsEchec=2` (au plus 2 parades calmes une fois
une parade non perdante trouvée, comme Stockfish ; +7 % de nœuds, mat toujours vu).

### Échelle des données Leela (9 décembre 2026)
lin1024c (complet.data, 93 % Leela) contre grand-1024k8 à la passe 200, à nœuds égaux : −24,6 ± 13
Elo (H0) ; avec `NnueScale=160` (lin1024c note 3,5 % plus bas, `comparer_reseaux.py`) : −14 ± 10.
`comparer_notes.py --fichier --reference /usr/games/stockfish:5000` (pente note du fichier / Stockfish
5k par tranche de |note| ; contrôle validation.txt 0,959 / 1,013 / 1,031 / 1,049) :

| fichier | 0-100 | 100-300 | 300-700 |
|---|---|---|---|
| validation_leela_fin.txt | 0,988 | 0,927 | 0,936 |
| grand.data | 0,878 | 0,899 | 0,974 |
| complet.data | 0,937 | 0,940 | 0,958 |
| melange.data (nos 800 M seules) | 0,947 | 1,001 | 0,991 |

Les notes Leela restent 5 à 13 % trop petites malgré l'harmonisation. `melange.data` = nos données :
elles servent de référence pour séparer les positions (`binpack hors-ref`, `corriger-hors-ref` :
correction sur place des seules positions absentes de melange.data, avec journal et reprise).
Courbe de départ : `correction_leela_sf5k.txt`.

Résultats (SPRT [0, 5], 8+0,08, 6 000 parties au plus) : QsEchec=1 −20 ± 16 (arrêté), QsEchec=2 −19 ± 17
(arrêté) ; CutNode=3 +2,6 ± 5,4, EvalTT=1 (sur CutNode=3) +2,8 ± 5,4, PvTT=1 (sur les deux) +3,4 ± 5,1,
tous trois sans verdict ; **confirmation CutNode=3 EvalTT=1 PvTT=1 contre l'ancienne version : +10,3 ±
6,0, H1 en 4 946 parties.** Les trois options sont activées par défaut ; nouveau bench : 5 033 002.

### Statistiques à la Stockfish : option `Stats` (9 décembre 2026)
Reprise de l'historique de continuation, cette fois comme Stockfish : tout sur la même échelle à
gravité (±16384) — historique principal [camp][départ menacé][arrivée menacée][départ][arrivée]
et continuation sur 1, 2, 4 et 6 demi-coups — et utilisé ENSEMBLE pour le tri des calmes
(note = 2 × principal + 4 continuations, ramenée entre 15 000 et 65 000) et, avec `Stats=2`, pour
la LMR à la place des paliers d'historique : r100 −= (note − StatsDecal) / StatsLmrDiv. Bonus
min(StatsBonus × prof − StatsBonus/2, StatsPlafond) au coup qui coupe, malus aux calmes essayés
avant. Les essais précédents (ContTri) mélangeaient deux échelles (historique sans gravité jusqu'à
2^20 et continuation ±16384) et ne servaient pas à la LMR.
Bench (prof. 13) : défaut 5 033 002 nœuds, coup calme qui coupe au rang moyen 0,498 ; Stats=1
4 615 635 (0,490) ; Stats=2 4 603 602 (0,459). Vitesse inchangée.
Premier essai de Stats=2 négatif (arrêté). Corrigé ensuite : tables Stats gardées d'un coup à
l'autre (`StatsGarde`=16 ; elles suivaient HistGarde=8, divisées par deux à chaque coup), meilleur
coup calme des nœuds PV récompensé aussi (pas seulement en cas de coupure). À tester : Stats=1
seul, puis Stats=2 StatsDecal=0 contre Stats=1. Bench Stats=2 : 3 535 490.
Stats=1 contre la version actuelle : −11,9 ± 8,6 Elo, H0 (2 596 parties). Quatrième échec de la
continuation : abandonnée (option gardée, désactivée).

### Historiques de correction : option `Corr` (9 décembre 2026)
Comme Stockfish (le premier essai `CorrHist`, une seule table de pions, avait donné −2) : trois
tables [camp au trait][empreinte 14 bits] — structure de pions ; cavaliers + fous + rois ; pièces
autres que les pions de chaque camp (deux entrées) — entrées ±1024 à gravité. Éval statique +=
(CorrPions × pions + CorrMineures × mineures + CorrNonPions × (non-pions blancs + noirs)) / 1024
centipions (32 / 24 / 24 : au plus ±32, ±24, ±48). Apprentissage en fin de nœud :
clamp((meilleure note − éval) × prof / 8, ±256), sauf meilleur coup = prise, échec, mat, ou borne
sans information (échec bas au-dessus de l'éval, haut en dessous). Corr=1 : recherche principale
(RFP, coup nul, futilité, ProbCut, improving utilisent l'éval corrigée) ; Corr=2 : aussi le stand
pat de la quiescence. Bench : 5 309 395 (Corr=1), 5 443 175 (Corr=2) ; vitesse −0,5 % et −5 %.
Corr=1 contre la version actuelle : −2,6 ± 8,0 Elo après 2 820 parties, arrêté (neutre). Notre
évaluation statique, déjà très bonne (comparer_notes : meilleure que celle de Stockfish à 100
nœuds), laisse peu à corriger. Option gardée, désactivée.

### Ajustements de LMR et d'élagage (9 décembre 2026), désactivés par défaut
| Option | Principe (Stockfish) | Bench prof. 13 |
|---|---|---|
| `LmrPlus=1` (`LmrPlusMarge` 40) | re-recherche après LMR un niveau plus profonde si la note réduite dépasse le meilleur de 40 + 2 × prof, un niveau moins si de moins de 9 | 4 245 671 |
| `TtPriseLmr=100` | calmes réduits d'un niveau de plus quand le coup de table est une prise | 3 944 907 |
| `CoupuresLmr=100` | réduits d'un niveau de plus si les enfants ont déjà coupé plus de 2 fois | 3 642 772 |
| `Posteriori=1` (`PosterioriMarge` 180) | un niveau de moins si l'éval a monté de plus de 180 depuis le parent (son coup était mauvais) | 4 438 655 |
| `FutPrise=250` (`FutPriseProf` 6) | prise ignorée si éval + 250 + 200 × prof + valeur prise ≤ alpha | 5 020 897 |
Bench par défaut inchangé (5 033 002), vitesse inchangée. L'élargissement progressif de la fenêtre
d'aspiration existe déjà (AspCroissance 191, par défaut).

### Diagnostic de la recherche : `diag_recherche.py` (10 décembre 2026)
Quel élagage écarte les bons coups ? Suites à solution connue dans `suites/` : `sts.epd` (1 500
positions STS, points par coup, licence MIT : `LICENCE_STS.txt`) et `tactique.epd` (389 positions
tactiques difficiles). Chaque configuration (la version actuelle, puis chaque élagage désactivé un
à un : RFP, coup nul, LMR, delta et SEE en quiescence, futilité, LMP, SEE, singulières, CutNode,
EvalTT) cherche avec le même budget ; score, positions résolues, et nœuds pour adopter
définitivement le bon coup (moyenne géométrique sur les positions résolues par toutes).
```bash
~/venv-echecs/bin/python diag_recherche.py suites/tactique.epd --noeuds 300000 --processus 20 \
    --reference "sf=/usr/games/stockfish"
~/venv-echecs/bin/python diag_recherche.py suites/sts.epd --noeuds 100000 --processus 20
```
Résultats (10 déc. 2026, ~/echecs-uci bench 5 033 002) — tactique.epd, 300 000 nœuds : base 61
résolues ; sans singulières 73, sans LMR 70, sans delta 64, sans coup nul 63 (bon coup trouvé
× 0,54 en nœuds) ; Stockfish 110. sts.epd, 100 000 nœuds : base 1 033 ; sans coup nul 1 049, sans
delta 1 043, sans EvalTT 1 042, sans CutNode 1 039 ; sans RFP 998, sans futilité 1 002 ; Stockfish
1 139. Aucun élagage n'explique l'écart avec Stockfish (+49 et +106) : il est dans l'ensemble de la
recherche. Pistes tirées : `Desactiver=8` (delta en quiescence : +3 / +10 sans, mêmes nœuds) et
`NulMargeBase` / `NulMargePente` (coup nul seulement si éval ≥ beta + base − pente × prof, comme
Stockfish ; bench 300/20 : 6 036 297, 150/15 : 4 603 557).

### Recherche 2 : nouvelle recherche, option `Recherche=2` (10 décembre 2026)
`core/engine/recherche2.inc` (inclus dans search.cpp) : recherche écrite d'un bloc d'après les
idées de Stockfish, sans reprendre son code. Tri sans tueurs ni contre-coup (historique principal
à gravité selon les menaces, continuation 1/2/4/6 demi-coups, historique des prises) ; LMR continue
fondée sur ces statistiques (nœuds cut, PV, improving, coup de table pris, compteur de coupures,
échec) avec re-recherche plus/moins profonde ; razoring, RFP fail-soft, coup nul dans les seuls
nœuds cut avec marge, IIR, ProbCut ; élagages près des feuilles sur la profondeur réduite (LMP
(3 + p²)/(2 − improving), futilité des prises et des calmes, historique, SEE) ; extensions
singulières (double, négatives, multi-cut) sans extension d'échec ; quiescence avec parades en
échec ; distance au mat ; bonus/malus des historiques, bonus au coup adverse après un échec bas.
Racine, aspiration, temps, fils, tables de finales : ceux de la recherche 1. Le bench par défaut
ne change pas (5 033 002).
Premières mesures (machine de développement, 2 cœurs, 20 parties, à confirmer) : à 50 ms par coup
3 / 5 / 12 contre la recherche 1 ; à 40 000 nœuds par coup 7 / 4 / 9. Nœuds par seconde plus bas
(0,9 M contre 1,2 M sur le bench) : tri plus coûteux (SEE, cases menacées à chaque nœud).
Point de départ du réglage : `spsa_r2.txt` (34 paramètres).
Recherche=2 contre la recherche 1 : −182 ± 31 Elo (H0, 316 parties). Le cœur est juste : toutes les
composantes désactivées (`R2Sans=131071`) contre la recherche 1 sans ses élagages, à profondeur 5
sur 12 positions, mêmes notes et mêmes coups (moins de nœuds). La perte vient donc des élagages et
réductions, mal réglés ensemble. `R2Sans` (somme de bits) désactive : 1 razoring, 2 RFP, 4 coup nul
limité aux nœuds cut, 8 IIR, 16 ProbCut, 32 LMP, 64 futilité des calmes, 128 élagage par
l'historique, 256 SEE, 512 futilité des prises, 1024 singulières, 2048 statistiques dans la LMR,
4096 re-recherche plus/moins profonde, 8192 futilité en quiescence, 16384 LMR, 32768 coup nul,
65536 SEE en quiescence. `R2EchecExt=p` : extension d'échec à partir de la profondeur p.
`diag_r2.sh` teste chaque composante désactivée contre la recherche 2 complète.
Relecture (10 déc. 2026, soir) : (1) erreur réelle corrigée — un coup élagué par futilité ne
relevait pas la meilleure note, d'où des bornes supérieures trop basses écrites dans la table ;
(2) LMP de Stockfish ((3 + p²)/(2 − improving)) remplacé par celui de la recherche 1 (7 + 1,54 p²,
`R2LmpBase`, `R2LmpPente`, `R2LmpSansAmel` %) : ce LMP de Stockfish, déjà essayé dans la recherche
1, y perdait 7 Elo ; ici divisé par deux sans improving, il était bien plus agressif encore.
Constat : en 2 s sur une position de milieu de partie, la recherche 2 atteint la profondeur 22
(1,36 M nœuds, 0,82 M nœuds/s) contre 15 pour la recherche 1 (1,65 M, 1,57 M nœuds/s) : beaucoup
trop sélective, et deux fois plus lente par nœud (tri : continuation sur 4 tables, SEE de chaque
prise, cases menacées à chaque nœud).
Erreur grave trouvée par diag_recherche.py à profondeur fixe (`--profondeur`) : la re-recherche
« un niveau plus profond » après la LMR, et la réduction négative des nœuds PV (+1), pouvaient
garder la même profondeur d'un niveau à l'autre ; la profondeur ne diminuait plus et la recherche
descendait jusqu'à la limite des tampons (191 appels imbriqués vus au débogueur, une profondeur 7
jamais terminée). Corrigé : ces prolongations seulement tant que ply < 2 × profondeur racine.
Extensions doubles aussi limitées sur le chemin (`R2DoubleMax` 6, comme la recherche 1). Après
correction, 20 parties à 50 ms : 2 / 2 / 16 — la recherche 2 reste très en dessous.
Suite (10 déc., nuit) : sans RFP, l'arbre explosait encore (6,3 M nœuds à profondeur 12 contre
0,14 M) : la re-recherche plus profonde et le +1 en PV, même limités à ply < 2 × racine, gardent la
profondeur constante le long de longues chaînes. Désactivés par défaut (`R2Prolonge`=0 ; dans la
recherche 1, LmrPlus perdait déjà 8 Elo). Coups tueurs et contre-coup remis dans le tri
(`R2Tueurs`=1). Sélection des coups par étapes (coup de table, bonnes prises, tueurs et contre-coup,
calmes notés seulement si on y arrive, mauvaises prises). Mini-matchs ici (20 parties) : 3 / 5 / 12 à
50 ms ; à 200 000 nœuds sur 150 positions tactiques, recherche 2 : 20 résolues contre 23 pour la
recherche 1, trouvées 3 × plus vite en nœuds. `diag_r2.sh` refait le diagnostic sur cette version.
Diagnostic du 11 déc. (variante contre recherche 2 par défaut, SPRT) : sans élagage par
l'historique **+50 ± 15 (H1)** — désactivé par défaut (`R2HistElag`=0) ; sans RFP −50, sans
singulières −46, sans SEE −31, sans LMP −20, sans futilité des calmes −6 (H0 : utiles) ; IIR,
statistiques de la LMR, coup nul limité aux nœuds cut, razoring : neutres (±5).
Fin du diagnostic : sans SEE en quiescence −27, sans tueurs ni contre-coup −42, avec extension
d'échec −11, sans ProbCut −5 (H0 : on garde le réglage par défaut) ; futilité des prises et
futilité en quiescence neutres (6000 parties). Suite : `r2b` (recherche 2 corrigée contre recherche 1),
puis SPSA, puis nouvel essai des techniques rejetées (élagage par l'historique, échecs en
quiescence, corrections, réglages de la LMR) sur la recherche 2 réglée.
Match `r2b` (recherche 2 corrigée contre recherche 1, cadence) : −42 ± 16 (H0, 900 parties), contre
−182 au départ. Vitesse : la recherche 2 fait ≈ 25 % de nœuds/s en moins, mais atteint 24-27 de
profondeur contre 17-19 : ses nœuds sont plus souvent des nœuds internes (génération, tri), plus
chers ; ce n'est pas un surcoût. Optimisations sans effet sur l'arbre (bench recherche 2 inchangé,
1 033 673 ; recherche 1 : 5 033 002) : génération des coups calmes différée (prises d'abord quand le
coup de table n'est pas calme), SEE calculée une seule fois par prise et au moment de la choisir
(sélecteur et quiescence), menaces et note statistique calculées une fois et seulement si
nécessaire ; gain mesuré ≈ 2-3 %.

**SPSA de la recherche 2** (909 itérations, 40 000 parties, 11-12 décembre) puis SPRT contre la recherche 1 :
**+14,2 ± 7,3 Elo (H1, 3610 parties, 8+0,08)**, soit ≈ 56 Elo gagnés par le réglage. La recherche 2
devient la recherche par défaut (`Recherche=1` pour l'ancienne). Bench par défaut : 1 047 147 nœuds
(recherche 1 : 5 033 002). Mouvements principaux : historiques rééquilibrés (malus max 1300 → 714,
bonus 160 → 224), LMR moins forte (décalage 4000 → 3094, diviseur 130 → 159, PV 100 → 127,
« améliore » 50 → 22, coupures 100 → 67), élagage plus serré près des feuilles (RFP 80 → 69, futilité
100 → 82, coup nul 300 → 235, SEE des prises 180 → 159), extensions doubles sans marge (20 → 0 : toute
extension singulière devient double, limitée par `R2DoubleMax` = 6, à régler). Prochains essais :
`R2DoubleMax`, élagage par l'historique, corrections, puis SPSA sur le réseau 1536.

**Vague 2 d'essais sur la recherche 2** (12 décembre, options désactivées par défaut, bench
inchangé 1 047 147) : `Corr=1` / `Corr=2` (historiques de correction de l'évaluation, déjà essayés
sur la recherche 1 : −2,6 ; 2 = aussi en quiescence), `R2BasNiv=2` (historique des 4 premiers
niveaux), `R2Pions=2` (historique par structure de pions, 512 structures), `R2PostLmr=1`
(continuations mises à jour après la re-recherche d'un coup réduit).

Résultats de la vague 1 (contre la recherche 2 réglée) : `R2QsTT=1` **+14,5 ± 7,3 (H1)**, adopté par
défaut (bench 920 212) ; `R2DoubleMax=3` +4,7 ± 5,6 (à retester), `R2DoubleMax=10` 0,1 ;
`R2HistElag=6000` −2,2, `R2HistElag=3000` −38 : élagage par l'historique abandonné.

**Vague 3** (options désactivées par défaut, bench inchangé 920 212) : `R2NulVerif` (vérification
du coup nul à partir d'une profondeur, zugzwang), `R2PetitPc` (petit ProbCut par la table),
`R2TripleMarge` (extension triple d'un coup de table calme), `R2Posteriori` + `R2PostMarge`
(ajustement de profondeur d'après la réduction du parent, « hindsight »), `R2EchecTri` (bonus de
tri des coups calmes qui donnent un échec direct), `R2Regle50` (éval atténuée par le compteur des
50 coups).

**Optimisation du code (12 décembre)** : compilation guidée par profil ajoutée à `uci/build.sh`
(`PGO=1`, désactivée par défaut) : aucun gain mesurable ici (machine à deux cœurs partagés, mesures
à ±10 %), à mesurer sur le serveur au repos. Cache des évaluations statiques essayé puis retiré :
≈ 30 % des évaluations auraient été évitées, sans gain de vitesse. Avec les accumulateurs mis à jour
paresseusement, le coût du réseau est surtout la mise à jour de l'accumulateur, qu'il faut faire de
toute façon pour les enfants ; la sortie (linéaire) ne coûte presque rien. Garder l'évaluation
dans la table de transposition n'apporterait donc rien non plus.

**Bilan des vagues 2 et 3** (contre la recherche 2 avec `R2QsTT=1`) : `R2Posteriori=1` +6,1,
`R2NulVerif=12` +4,5, `R2EchecTri=8000` +4,3, `Corr=2` +3,5 (tous non concluants seuls) ; neutres
ou perdants : `Corr=1` −4,6, `R2Pions=2` −5,1, `R2BasNiv=2` −1,9, `R2PostLmr=1` −1,0,
`R2PetitPc=300` +0,7, `R2TripleMarge=60` −1,6, `R2Regle50=1` −2,7, `R2DoubleMax=3` +0,1.
**Combinaison des quatre premiers : +17,3 ± 8,2 Elo (H1)**, adoptée par défaut. La correction de la
recherche 2 a désormais sa propre option, `R2Corr` (défaut 2) ; `Corr` ne concerne plus que la
recherche 1. Nouveau bench par défaut : 1 109 661 (tout désactivé : 920 212 ; recherche 1 :
5 033 002). `spsa_r2.txt` reprend ces défauts et ajoute `R2NulVerif`, `R2PostMarge`, `R2EchecTri`.

**Nettoyage du 13 décembre** : l'ancienne recherche (« recherche 1 ») est retirée, avec toutes ses
options ; `recherche2.inc` devient `core/engine/recherche.inc`. Options des essais rejetés retirées
(`R2BasNiv`, `R2Pions`, `R2PostLmr`, `R2PetitPc`, `R2TripleMarge`, `R2Regle50`, `R2HistElag`,
`R2Prolonge`, `R2EchecExt`, `R2Plus` — qui n'agissait que via `R2Prolonge`) ; `R2QsTT` et `R2Tueurs`
sont maintenant toujours actifs ; `Recherche`, `Desactiver`, `Corr`, `Stats`, etc. n'existent plus.
Le moteur passe d'environ 200 à 75 options UCI (dont les options du réseau). Le tri de la racine
est réduit à ce qu'il faisait réellement (coup de la profondeur précédente, prises, promotions).
Arbre inchangé : bench 1 109 661. Les options gardent le préfixe `R2…`. `spsa_r2.txt` devient
`spsa_parametres.txt` (défaut de `spsa.py` et `suivre_spsa.sh`) ; `diag_r2.sh`,
`diag_recherche.py` et `resoudre.py` utilisent `R2Sans` à la place de `Desactiver`.

**Gestion du temps (13 décembre)** : paramètres exposés en options, défauts = comportement d'avant
(bench inchangé 1 109 661) : `TempsCoups` (30 : limite souple = restant / 30 + increment ×
`TempsInc` %, 75), `TempsDur` (300 : limite dure = 3 × souple, au plus le tiers du restant),
`TempsProchaine` (50 : pas de nouvelle profondeur après souple × facteur × 50 % ; supposait qu'une
profondeur coûte 2 × la précédente, la recherche actuelle branche à ≈ 1,55) et `TempsArret` (0 ;
> 0 : arrêt au cours d'une profondeur à souple × facteur × %, le coup partiel restant utilisable
grâce à `CoupPartiel`). Les facteurs (stabilité du meilleur coup, part de nœuds, chute de la note)
sont inchangés.

**Réseaux en cascade (13 décembre)** : les 22 options du petit réseau, de la sortie rapide (« …hr »)
et des réseaux emboîtés (« …e », « …e2 », « …el ») sont retirées du moteur, ainsi que l'option
`EvalFilePetit`. Le code de `nnue.cpp` reste (mêmes réglages internes par défaut) : il est mêlé à la
mise à jour des accumulateurs par tranches, au chargement des formats et aux outils (`valider`,
`construire_cascade`). Avec nos réseaux linéaires, la sortie ne coûte presque rien : une cascade
n'a rien à économiser (voir l'essai du cache d'évaluation). Bench inchangé : 1 109 661.

**Réseaux : linéaires seulement (13 décembre)** : `core/engine/nnue.cpp` est réécrit pour les seuls
réseaux linéaires (768 → N → SCReLU → 1 ou 8 seaux de sortie, 1, 4 ou 8 seaux de roi) de 256 à
2048 neurones par camp (256, 512, 768, 1024, 1536, 2048). Retirés : couches cachées (« …h »), sortie
rapide (« …hr »), réseaux emboîtés (« …e », « …e2 », « …el », « …c »), petit réseau et cascade,
mise à jour par tranches, mesures de la cascade ; `construire_cascade.cpp` et l'option `--petit`
d'`integrer_reseau.py` aussi. 1400 → 500 lignes. Calcul identique (bench 1 109 661), vitesse égale
ou un peu meilleure. `core/tests/test_nnue.cpp` compare maintenant chaque architecture à une
référence en virgule flottante lue dans le fichier (écart ≤ 1 cp) et vérifie l'incrémental, de
256 à 2048 neurones, avec AVX2 et sans.

**Vote des fils (13 décembre)** : option `VoteFils` (0 par défaut). À la fin d'une recherche à
plusieurs fils, chaque fil propose le meilleur coup de sa dernière profondeur terminée, pondéré par
(note − pire note + 14) × profondeur, comme Stockfish ; un mat en notre faveur l'emporte (le plus
court) ; seuls les coups de la racine du fil principal comptent (filtrage des tables de finales).
Test : `FILS=4 ./tester.sh vote4 "Threads=4 VoteFils=1" "Threads=4"`.

**Adversaires plus forts (13 décembre)** : `installer_moteurs.sh` sait installer carp3, blackmarlin9,
koivisto9, seer28, halogen16 et berserk14 (procédures vérifiées ici ; Black Marlin : réseau Git LFS
téléchargé à part ; Seer : réseau du dépôt seer-training). À ajouter à `moteurs_ccrl.txt` avec leur
cote CCRL Blitz 1 cœur, pour `match_ccrl.sh` (cadence étalonnée sur le Blitz CCRL).

**Second SPSA de la recherche (13-14 décembre)** : 909 itérations, puis SPRT contre les défauts
précédents : **+27,6 ± 10,4 Elo (H1, 1744 parties)**. Valeurs adoptées par défaut (bench 1 125 373,
identique à l'ancien binaire avec ces options). Mouvements principaux : coup nul bien plus facile
(`R2NulBase` 235 → 109, rendu sûr par la vérification), `R2LmrDecal` 3094 → 2355, `R2MalusMax`
714 → 485, `R2LmrCoupures` 67 → 44, `R2RfpMarge` 69 → 60. Bornes du prochain SPSA élargies :
`R2MalusMax` ≥ 200, `R2IirProf` ≥ 2. Bilan de la semaine en parties contre nous-mêmes : ≈ +73 Elo
(+14 SPSA 1, +14,5 table en quiescence, +17 options, +27,6 SPSA 2).

**Gestion du temps (14 décembre)** : `TempsProchaine=65` +14,4 ± 7,3 (H1), `TempsCoups=25`
+11,8 ± 6,3 (H1), `TempsArret=100` −16,4 et `TempsArret=150` −5,7 (H0), `TempsCoups=40` ≈ −16
(arrêté). **Combinaison `TempsProchaine=65 TempsCoups=25` : +30,2 ± 10,3 Elo (H1)**, adoptée par
défaut. Le moteur était trop économe : avec la recherche actuelle (branchement ≈ 1,55), une
profondeur de plus coûte moins qu'avant. Couper une profondeur en cours (`TempsArret`) perd.
Plusieurs fils : 4 fils contre 1 = +122,5 ± 18,9 Elo (H1) ; vote des fils (`VoteFils=1`) −6,6 ±
9,3 en 1480 parties (arrêté, laissé désactivé). `tester.sh` corrigé : un `Threads=` ou `Hash=` de
camp n'est plus écrasé par les valeurs communes de `-each`.

**Réseau intégré : lin1536c, passe 400 (14 décembre)** — `reseaux/echecs1536x8k8-lin1536c-400.bin`,
1536x8k8, échelle 154 (même échelle que grand-1024k8 : pentes 1,00 à 1,04 avec `comparer_reseaux.py`).
Contre grand-1024k8-400 : +36,4 ± 13,1 à 20 000 nœuds (H1), −3,8 ± 7,3 à 8+0,08 (3098 parties,
arrêté), **+5,7 ± 7,8 à 30+0,3** (2000 parties) : l'avantage grandit avec la cadence (13,7 % de
nœuds/s en moins, qui coûtent de moins en moins). Validation passe 380 : −0,213 (`validation.txt`),
−0,622 (Leela corrigé). Bench par défaut : 1 090 163. Version web 8.0.

**Nettoyage (14 décembre)** : l'entraîneur (`entrainement/src/main.rs`, 943 → 288 lignes) ne
garde que les réseaux linéaires que lit le moteur : `N`, `Nx8`, `Nx8k4`, `Nx8k8` avec N = 256,
512, 768, 1024, 1536 ou 2048 (couches cachées `h`/`hr`, emboîtés `e`/`e2`/`el` et tranches `c`
retirés, ainsi que `ECHECS_ETAPE`, `ECHECS_PROGRESSIF`, `ECHECS_SEPARE`, `ECHECS_LR_NIVEAUX`,
`ECHECS_DEPART`, `ECHECS_DEBUT`, `ECHECS_POIDS_*`). Scripts retirés : `regler_marges.sh`
(remplacé par `tester.sh`), `spsa_emboite.txt`, `spsa_dext.txt`, `depart_hr.py`, `paliers.sh`,
`garder_poids.py`, `decouper_poids.py` ; `verifier_architectures.sh` ne teste plus que les
réseaux linéaires. Réseaux 256 et 512 retirés de `reseaux/` (restent grand-1024k8-400, référence
de comparaison, et lin1536c-400, intégré). Les sections plus haut qui les citent sont historiques.

**Vitesse du 1536 (14 décembre)** : profil (callgrind, bench 11) : la mise à jour complète par la
table Finny ne traitait que 8 % des lignes de poids mais coûtait plus d'instructions que toutes
les mises à jour incrémentales (643 M contre 475 M) : sa boucle « par blocs » n'était vectorisée
que bloc par bloc, avec l'aller-retour d'un tableau local en mémoire. Réécrite en passages
ajout + retrait sur l'accumulateur de la table (comme `majFusion`) : 79 M d'instructions,
−13,5 % d'instructions sur toute la recherche, ≈ +8 % de nœuds/s ici. Bench inchangé (1 090 163).
Le reste du coût du réseau : `majFusion` (≈ 14 %, l'essentiel des défauts de cache) et la sortie
SCReLU (≈ 15 %). Sur le serveur (Ryzen, L3 16 Mo) : **+8,5 %** de nœuds/s (`vitesse.sh`, médianes et maximums
concordants). Préchargement des lignes de poids dès le coup joué (essai `PRECHARGE=1`) : −1 à
−2 %, retiré. `nnue/vitesse.sh <binaire A> <binaire B> [N]` : bench alterné, médianes et maximums.

**Grandes pages (14 décembre)** : table de transposition et poids du réseau alloués par blocs
alignés sur 2 Mo, marqués `madvise(MADV_HUGEPAGE)` sous Linux (`core/engine/memoire.h` ; ailleurs
simple allocation alignée). Lus à des adresses aléatoires, ils provoquaient des défauts de TLB
avec des pages de 4 Ko. Avec une table de 512 Mo (`HASH=512 nnue/vitesse.sh`) : +17 % (médianes),
+11 % (maximums) ici ; au bench (table de 16 Mo) : +1 à +8 %, dans le bruit. Bench inchangé.
`vitesse.sh` mesure maintenant aussi avec une grande table (`HASH=… PROF=…`). Version web 8.1 ; 8.2 avec le Chess960 (moteur UCI et web, même numéro).

**Préparation d'une version publique (14 décembre)** : `VERSION` de `uci/main.cpp` passe de 1.0 à
8.1 (même numéro que la version web). Nouvelles options UCI : `Move Overhead` (marge de temps par
coup, 30 ms par défaut, la marge fixe d'avant) et `Hash` jusqu'à 65 536 Mo (table réduite de
moitié tant que la mémoire manque). `uci/publier.sh` : exécutables statiques Linux et Windows
(AVX2, SSE4.2) et notes de version (`uci/LISEZMOI_PUBLICATION.txt`) dans `dist/`. Bench inchangé.
Pas de Chess960, de MultiPV ni de réflexion sur le temps de l'adversaire (ponder).

**Chess960 (14 décembre)** : option UCI `UCI_Chess960`. Le roque 960 est codé « le roi prend sa
tour » (`Move::to` = case de la tour), seule notation sans ambiguïté (en 960, Rb1-c1 peut être un
coup simple ou le grand roque) ; aux échecs classiques, codage inchangé (e1g1) : bench identique,
1 090 163. `Board::tourRoque[4]` (cases de départ des tours, fixées par la FEN) et
`Board::chess960` ; FEN en KQkq, Shredder-FEN ou X-FEN ; `makeMove`/`unmakeMove` retirent roi et
tour avant de les poser (cases qui se chevauchent en 960) ; SEE nulle et coup de table « calme »
pour un roque. Vérifications : `core/tests/test_960` (≈ 113 000 coups aléatoires depuis les 960
départs, dont ≈ 1 000 roques : hachage, FEN, NNUE incrémental, restauration), comparaison des
coups légaux à python-chess (38 400 positions, 0 écart, et positions pièges) et perft(3), et
parties UCI 960 arbitrées par python-chess (aucun coup illégal).

**Options renommées et interrupteurs retirés (14 décembre)** : les options de la recherche perdent
leur préfixe R2 (« recherche 2 », la seule depuis le 13 décembre) : `R2RfpMarge` → `RfpMarge`,
etc. ; `R2Bonus`, `R2BonusMax`, `R2Malus`, `R2MalusMax` → `HistBonus`, `HistBonusMax`,
`HistMalus`, `HistMalusMax` ; `R2Sans` → `Desactiver` (diagnostic) ; `NnueAspiration` →
`Aspiration`. Les champs de `MargesRecherche` et les fonctions de `recherche.inc` suivent.
`spsa.py` et `suivre_spsa.sh` traduisent les anciens noms (états et journaux d'avant) ;
`./spsa.py --options <état.json>` écrit la ligne d'options d'un état avec les noms actuels.
Interrupteurs figés retirés (code gardé avec leur valeur adoptée) : `CoupPartiel` (1),
`NoeudsTemps` (1), `TTSeaux` (1), `GestionTemps` (1), `R2Posteriori` (1), `R2Corr` (2) ; essais
rejetés retirés avec leur code : `TempsArret` (arrêt au cours d'une profondeur), `VoteFils`.
`diag_r2.sh` devient `diag_composantes.sh` (diagnostic, ou simplification avec
`ELO0=-5 ELO1=0`). Bench inchangé : 1 090 163. Les sections plus haut gardent les anciens noms.

**Variante principale complète et reprise des notes (15 décembre)** : le moteur affiche sa
variante principale entière dans `info … pv` (tableau triangulaire rempli aux nœuds PV, sans
effet sur la recherche : bench inchangé, 1 090 163 ; variantes vérifiées légales par python-chess,
1 et 2 fils, Chess960 compris). `gen_donnees.py` s'en sert : la note d'une position P est la
valeur de P' (après le meilleur coup m1) ; quand m1 est joué, P' reçoit la note opposée sans
nouvelle recherche, et m2 (coup suivant de la variante) décide si P' est « calme ».
`--sans-reprise` rend l'ancien comportement. GrandRoque contre lui-même (deux instances), noté
par lui-même à 10 000 nœuds : 48 % des recherches du noteur évitées. Écart à une référence
(GrandRoque à 300 000 nœuds, 200 positions) :

| note de P' | écart moyen | écart médian |
|---|---|---|
| recherche de P' à 10 000 nœuds (ancien) | 44 à 46 cp | 28 à 30 cp |
| reprise, joueur à 10 000 nœuds | 55 cp | 36 cp |
| reprise, joueur à 15 000 nœuds | 45 cp | 32 cp |
| reprise, joueur à 20 000 nœuds | 41 cp | 24 cp |

Une note reprise vient d'une profondeur de moins : à budget égal elle est un peu moins juste,
mais elle ne coûte rien. Contre un adversaire, reprise à 20 000 nœuds = même travail du noteur
que l'ancien réglage à 10 000 (une recherche de 20 000 au lieu de deux de 10 000), notes plus
justes et joueur plus fort. Avec Stockfish comme noteur, la reprise vaut aussi, quand le coup
joué est le sien.

**Parties de Chess960 dans la génération (15 décembre)** : `gen_donnees.py --chess960 PART`
(défaut 0,1) joue cette part des parties depuis une des 960 positions de départ (puis 4 ou 5
demi-coups au hasard), moteurs en `UCI_Chess960`. But : des positions plus variées (pièces à des
places inhabituelles, roques depuis d'autres cases) pour un réseau plus robuste, et un meilleur
début de partie en 960. Positions écrites sans droits de roque (le réseau ne les lit pas) : FEN
ordinaire. Coups lus par `parse_uci` (notation classique ou 960) ; un coup illégal (adversaire
sans UCI_Chess960) abandonne la partie. Essai : 16 parties (8 en 960), 1 009 positions valides,
aucun coup mal lu, reprise des notes active aussi en 960. `--chess960 0` pour un jeu de
validation comparable aux anciens.

**Troisième SPSA, réseau 1536 (14-16 décembre)** : 80 000 parties, ≈ 1800 itérations, depuis les
valeurs du second SPSA. SPRT des valeurs finales contre les précédentes (nouveau binaire des deux
côtés, 8+0,08) : **+7,9 ± 4,8 Elo, H1, 5 984 parties** (1168 V, 1032 D, 3784 N). Adoptées par
défaut ; bench du binaire intégré = ancien binaire avec la ligne d'options : **1 137 731**.
Principaux mouvements : futilité des coups calmes plus agressive (`FutBase` 73 → 56, `FutPente`
76 → 55, `RfpMarge` 60 → 48), coup nul plus tôt (`NulBase` 109 → 82), prudence sur les prises
(`FutPrise` 251 → 275, `ProbMarge` 199 → 212, `RazBase` 413 → 435), LMR ciblée sur les nœuds
« cut » (`LmrCut` 155 → 188, `LmrCoupures` 44 → 20, `LmrDecal` 2355 → 964), extension singulière
dès la profondeur 5, historiques plus forts (`HistBonusMax` 1797 → 2057, `HistMalus` 268 → 319),
échecs calmes triés plus tôt (`EchecTri` 7778 → 8553). `DoubleMarge` (restée à 0 tout le SPSA)
devient une constante. `spsa_parametres.txt` repart des nouvelles valeurs. Version 8.3.

**Génération de données propres (`generer.sh`, 16 décembre)** : GrandRoque 8.3 (copie `~/gr-gen`)
joue et note à 20 000 nœuds (budget à confirmer par `comparer_notes.py`), contre lui-même (2
entrées sur 9) et les sept moteurs du tournoi CCRL (Halogen 12, Carp 3, Black Marlin 9, Koivisto
9, Seer 2.8, Halogen 16, Berserk 14), au même budget au départ : leurs forces variées donnent à la
fois des parties serrées et des avantages nets à convertir ou défendre. Budget d'un adversaire
ajusté (`N_<nom>=…`) seulement s'il donne moins de 25 % ou plus de 75 % (`gen_donnees.py
--bilan`). Livre `ouvertures.epd` + 2 demi-coups au hasard, 10 % de Chess960, arrêt à 3 pièces
avec les tables, reprise des notes. Sortie `donnees_gr2`, objectif 600 M. Après 24 h : débit,
taux de reprise, `diag_notes.py` (échelle des notes de GrandRoque).
Chess960 et adversaires : une partie n'est jouée en 960 que si les trois moteurs annoncent
`UCI_Chess960` (Carp 3 ne l'annonce pas et s'arrêtait sur les positions 960) ; les positions 960
sont envoyées en Shredder-FEN (Black Marlin 9 plantait sur l'X-FEN de python-chess :
InvalidCastlingRights).

**Données à ajouter au prochain mélange (hors `complet.data`, 16 décembre)** : `donnees_gr`
(41,4 M : GrandRoque contre Stockfish, noté par Stockfish à 5 000 nœuds), `donnees_s2_suite`
(113,4 M, deuxième serveur : Stockfish 5 000 nœuds contre lui-même, noté par lui-même ;
`donnees_s2`, 86,6 M, est déjà dans `grand.data` donc dans `complet.data`, comme `donnees`,
800 M), `donnees_gr2`
(génération en cours : GrandRoque joueur et noteur à 50 000 nœuds, Halogen 12 à 150 000). Les
trois sont à l'échelle de Stockfish 5 000 nœuds (`comparer_notes.py` : même facteur, 1,35, pour
GrandRoque à 20 000 et 50 000 nœuds) : préparation par `preparer_donnees.sh`, sans correction
d'échelle.
Assemblage : `construire_melange.sh` (1. conversion de `donnees_gr` et `donnees_gr2` ;
2. `donnees_propres/nouvelles.data` = nos positions absentes de complet (`donnees_s2_suite`,
`donnees_gr`, `donnees_gr2`), puis `donnees_propres/propres.data` = `donnees` + `donnees_s2` +
REPETER × `nouvelles.data` ; 3. `donnees/entrainement.data` = `complet.data` + `propres.data`).
Par tour du mélange : Leela vue une fois, nos anciennes données deux fois, les nouvelles REPETER
fois (17 décembre). `VERIFIER=1` affiche les tailles et la part de nos données sans rien écrire.
Paliers du taux au choix : `ECHECS_PALIERS=400,650` (numéros absolus de superbatch), avec
`ECHECS_REPRISE` pour arrêter et repartir selon la courbe de validation.

**Prochain réseau, plan (16 décembre)** : reprise du 1536 actuel depuis sa sauvegarde 180, la
dernière au taux fort (0,001 jusqu'à 45 % de 400), sur le nouveau mélange, 600 superbatches au
total (environ 4 jours) : 180 → 270 au taux 0,001 (le réseau se réorganise avec nos données),
270 → 540 à 0,0001, 540 → 600 à 0,00001. Le total doit rester au-dessus de 400, sinon le taux
tombe dès la reprise. Meilleur compromis que l'affinage depuis la passe 400 (taux faible
seulement) et qu'un départ de zéro (environ 1,5 jour de plus) :

    cd entrainement
    ECHECS_REPRISE=checkpoints/lin1536c-180 nohup cargo run -r --features rocm -- \
        ../donnees/entrainement.data 600 154 0.2 lin1536r 10 1536x8k8 > ../reprise180.out 2>&1 &

Puis validation des sauvegardes (450 à 600), matchs à nœuds égaux et à la pendule contre
lin1536c-400, intégration si meilleur, et SPSA. Pour isoler l'apport de nos données : la même
reprise sur `complet.data` seul, en témoin.

**2048 lancé (16 décembre au soir)** : depuis zéro sur `complet.data`, total volontairement grand
(2 000 superbatches : taux 0,001 jusqu'à la passe 900) pour que le réseau s'organise au taux fort
sans être figé, pendant que la génération avance :

    cargo run -r --features rocm -- ../donnees/complet.data 2000 154 0.2 lin2048 10 2048x8k8

Quand le mélange enrichi sera prêt (`construire_melange.sh`, ≈ 25 % de nos données) : arrêt, puis
reprise depuis la dernière sauvegarde N sur `entrainement.data` avec un total ≈ (N + 100) / 0,45,
pour 100 superbatches au taux fort sur nos données avant la baisse (le plan est recalculé à
chaque reprise). La reprise du 1536 depuis la passe 180 reste la solution de repli si le 2048
(≈ 25 % plus lent à évaluer) ne gagne pas assez.

## Essais de recherche du 18 décembre 2026, SPSA de la gestion du temps

SPRT [0, 5] à 8+0.08 contre la 8.3, tous retirés :
- historique par structure de pions dans le tri : +2,0 ± 5,3 (6000 parties, non concluant) ;
  aussi dans la LMR : −4,5 ± 5,6 (H0) ;
- correction de l'évaluation par continuation (deux derniers coups, poids 24) : −2,8 ± 5,4 ;
- historique des premiers niveaux (ply < 4) : −0,1 ± 5,3 (neutre).

Gestion du temps : les constantes du facteur de la limite souple (stabilité du meilleur coup,
part de ses nœuds, baisse du score) deviennent des options (TempsStab0…4, TempsPartBase/Pente,
TempsScoreDiv/Min/Max), mêmes valeurs par défaut. `spsa_temps.txt` : 14 paramètres de temps.

SPSA du temps terminé le 19 décembre (681 itérations, 30 000 parties) : TempsCoups 23, TempsInc
87, TempsDur 329, TempsProchaine 71, TempsStab 206/156/112/92/81, TempsPartBase 154,
TempsPartPente 145, TempsScoreDiv 262, TempsScoreMin 86, TempsScoreMax 166. SPRT contre les
valeurs précédentes : **+29,3 ± 10,5 Elo, H1** en 1544 parties. Nouvelles valeurs par défaut.
Tendance : utiliser presque tout l'incrément, réfléchir plus quand le meilleur coup change.

Règle des 50 coups (évaluation × (200 − n) / 200), 19 décembre : +3,6 ± 5,3 sur 6000 parties,
puis −0,5 sur 4538 de plus ; cumul +1,6 ± 4,3 Elo (cumuler_sprt.py), non concluant. Non retenue.

## Essais du 20 décembre 2026 : idées de Stockfish et de Halogen

Options désactivées par défaut (0), à tester par SPRT :

- `Cuckoo=1` : répétition évitable au coup suivant (table « cuckoo » des 3668 coups réversibles).
  Si le camp au trait peut revenir par un coup à une position déjà vue, la note vaut au moins
  nulle (alpha relevé à 0). Vérifiée contre une recherche exhaustive des coups légaux : aucun
  désaccord sur 400 000 nœuds.
- `TTGenMarge=400` (et `TTGenProf=5`) : coupure par la table généralisée, une borne basse
  jusqu'à 5 niveaux moins profonde mais au moins 400 au-dessus de beta suffit.
- `TTPrudence=1` : pas de coupure par la table si la position s'est déjà vue ou si le compteur
  des 50 coups atteint 96.
- `CoupureDouce=1` : note d'une coupure bêta ramenée à (note × prof + beta) / (prof + 1).

    PAUSE_GEN=1 ./tester.sh cuckoo "Cuckoo=1" "Cuckoo=0"
    PAUSE_GEN=1 ./tester.sh tt_lot "TTGenMarge=400 TTPrudence=1 CoupureDouce=1" "TTGenMarge=0 TTPrudence=0 CoupureDouce=0"

Résultats (8+0.08) : `Cuckoo=1` −0,7 ± 5,9 Elo en 4742 parties (arrêté, neutre) ; lot TT
(`TTGenMarge=400 TTPrudence=1 CoupureDouce=1`) +1,4 ± 5,3 en 6000 parties, non concluant. Aucun
n'est activé ; les options restent pour le SPSA final (TTGenMarge, TTGenProf).

## Essai « menaces » (préparé le 20 décembre 2026)

Idée : la première couche est une somme de contributions pièce par pièce, qui ne peut pas
exprimer directement « telle pièce attaque ou défend telle autre ». On ajoute, pour chaque pièce
autre qu'un roi, une entrée « pièce × case × état » (`entrainement/src/menaces.rs`, calcul C++
identique dans `menaces.h`). L'état combine le plus petit attaquant adverse (aucun, pion,
cavalier/fou, tour, dame/roi), le meilleur défenseur (aucun, pion, autre) et le rapport
attaquants/défenseurs (moins, autant, plus) : 45 états, une seule entrée active par pièce. Une
pièce clouée à son roi n'attaque et ne défend que le long de la ligne du clouage, et active en
plus une entrée d'un bloc « clouée » (768 entrées, additif, plutôt que de doubler les états).
Un poids commun « pièce sur case » (factorisation) est partagé par les 8 seaux de roi, les 45
états et le bloc « clouée ». Entrées : 768 × (8 + 46) = 41 472 ; poids ≈ 32 M en 768 neurones,
≈ 64 M en 1536. Architectures `768x8k8m`, `1536x8k8m` ; le moteur ne les lit pas encore :
`valider_menaces` les évalue (même arithmétique entière que le moteur ; sur un réseau sans
menaces, il redonne exactement `valider`).

Contrôles : `./verifier_menaces.sh ../donnees/complet.data` (entrées Rust et C++ identiques sur
2000 positions, puis mini-entraînement et comparaison bullet / C++).

Essais : mêmes réglages que lin1536c (complet.data, 400 superbatches donc taux 0,001 jusqu'à la
passe 180, échelle 154, WDL 0,2), arrêtés vers la passe 40, comparés aux sauvegardes 20, 30, 40
de lin1536c sur `validation_leela_fin.txt`. D'abord le 768 (candidat réaliste en vitesse : il
doit au moins égaler le 1536 sans menaces), puis le 1536 (plafond) :

    cd entrainement
    nohup cargo run -r --features rocm -- ../donnees/complet.data 400 154 0.2 menaces768 10 768x8k8m > ../menaces768.out 2>&1 &
    nohup cargo run -r --features rocm -- ../donnees/complet.data 400 154 0.2 menaces1536 10 1536x8k8m > ../menaces1536.out 2>&1 &
    cd .. && ./valider_menaces validation_leela_fin.txt 154 0.2 \
        entrainement/checkpoints/lin1536c-{20,30,40}/quantised.bin entrainement/checkpoints/menaces768-{20,30,40}/quantised.bin

Conversion (lin1536c-400 contre grand-1024k8-400 : −4,8 % d'erreur Leela pour +36,4 Elo à nœuds
égaux) : ≈ 7,5 Elo à recherche égale par % d'erreur en moins (5 à 10).

Repère : le 2048 faisait −1 % à −2 % d'erreur par rapport au 1536 à passes égales, pour 11 % de
vitesse en moins. Les menaces coûteront sans doute 15 à 30 % de vitesse : il faudra nettement
plus pour justifier le code moteur.

Mesure du coût dans le moteur (20 décembre, bench 13, simulation avec les vrais numéros
d'entrée et une matrice de poids de taille réelle, mises à jour non fusionnées) : 3,3 entrées de
base changent par nœud contre 6,0 entrées de menaces de plus ; calcul des états ≈ 775 cycles par
nœud. Vitesse : calcul des états seul −20 %, avec mises à jour des deux accumulateurs (1536)
−58 % en int16, −54 % en int8. Bien plus que l'estimation initiale (15 à 30 %) : une version
utilisable devra réduire la largeur touchée par les menaces (par ex. 256 neurones sur 1536,
coût ÷ 6) et calculer les états de façon incrémentale.
