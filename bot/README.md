# Bot de jeu en ligne

Un adversaire toujours disponible dans le lobby. Le bot est **un client comme les autres** : il
s'enregistre, sonde, accepte les défis et joue avec le vrai moteur C++. **Aucune ligne
d'`api.php` ne change**, et le serveur ne sait pas qu'il n'est pas humain.

C'est le point important : `api.php` arbitre *toutes* les parties, humaines comprises. Y
greffer un moteur de jeu ferait courir à chaque partie humaine le risque d'un défaut introduit
pour les bots. Et le moteur C++ n'est de toute façon pas appelable depuis PHP — un bot côté
serveur jouerait avec une recherche écrite en PHP, sans rapport avec les ~2600 Elo du moteur.

Le bot **ne défie personne**, il attend d'être défié. Deux conséquences voulues : un bot ne peut
pas en défier un autre, et aucun joueur humain n'est sollicité.

## Compilation

Rien d'autre que `g++` et la bibliothèque standard — ni libcurl, ni OpenSSL, puisqu'il n'y a pas
de TLS à établir.

```bash
cd bot
bash build.sh                 # produit ./echecs-bot
```

## Installation sur la VM Apache

```bash
sudo install -m 0755 echecs-bot /usr/local/bin/
sudo useradd --system --no-create-home --shell /usr/sbin/nologin echecs-bot
sudo install -m 0644 echecs-bot@.service /etc/systemd/system/
sudo mkdir -p /etc/echecs-bot
sudo install -m 0644 exemples/moyen.conf /etc/echecs-bot/moyen.conf
sudo nano /etc/echecs-bot/moyen.conf          # URL, HOTE, PSEUDO
sudo systemctl daemon-reload
sudo systemctl enable --now echecs-bot@moyen
journalctl -u echecs-bot@moyen -f
```

L'unité est un **modèle** : le nom après l'arobase désigne son fichier de configuration. Trois
niveaux de jeu ne demandent donc que trois fichiers de quelques lignes, et pas trois unités à
maintenir.

```bash
sudo systemctl enable --now echecs-bot@debutant echecs-bot@moyen echecs-bot@avance
```

Les quatre exemples fournis se nomment `Ordinateur débutant`, `Ordinateur facile`,
`Ordinateur moyen` et `Ordinateur avancé`. C'est ce nom que l'adversaire voit pendant toute la
partie, et il décide aussi de la place du bot dans le lobby, trié par pseudonyme : un nom
commençant par `Bot` monopoliserait les premières lignes au-dessus des joueurs humains.

**Au plus 20 caractères** : le serveur tronque au-delà. `Ordinateur (débutant)` en fait 21 et
perdrait sa parenthèse fermante — d'où les noms sans parenthèses. À noter que la troncature
était faite en *octets* jusqu'ici, ce qui pouvait sectionner un caractère accentué en deux et
produire un nom invalide ; c'est corrigé dans `web/api.php`, et cela valait pour les joueurs
humains autant que pour les bots.

## À quelle adresse le bot s'adresse-t-il

Le bot tourne sur la machine qui sert `api.php`, donc **en clair, en boucle locale**. Mais un
piège attend là : l'en-tête `Host` désigne le *vhost*, et le vhost public redirige très
probablement vers HTTPS — or le bot ne suit pas les redirections, volontairement (il le signale
alors explicitement dans son journal plutôt que d'échouer sans raison lisible).

D'où le découplage entre l'adresse de **connexion** et l'en-tête **Host** :

```ini
URL=http://127.0.0.1:8099/echecs/api.php
HOTE=mon-site.example
```

Le plus simple est un vhost interne qui ne redirige pas, écoutant seulement en boucle locale :

```apache
Listen 127.0.0.1:8099

<VirtualHost 127.0.0.1:8099>
    ServerName mon-site.example
    DocumentRoot /var/www/html             # la même racine que le vhost public
    <Directory /var/www/html/echecs>
        Require local
    </Directory>
</VirtualHost>
```

Rien n'est exposé au réseau : `Listen 127.0.0.1:8099` et `Require local` ferment la porte.
`HOTE` peut rester vide si l'`URL` porte déjà le bon nom d'hôte et que ce nom ne redirige pas.

## Options

| Option | Rôle | Défaut |
|---|---|---|
| `--url` | adresse d'`api.php`, en clair | `http://127.0.0.1/echecs/api.php` |
| `--hote` | en-tête `Host` forcé, pour désigner le vhost | déduit de l'URL |
| `--pseudo` | nom affiché dans le lobby | `Bot` |
| `--niveau` | `debutant` / `facile` / `moyen` / `avance` | `moyen` |
| `--sondage-lobby` | cadence au repos, en ms | `5000` |
| `--sondage-partie` | cadence en attente du coup adverse, en ms | `1000` |
| `--reflexion-min` | durée minimale avant de répondre, en ms | `800` |
| `--delai-http` | délai de garde du transport, en ms | `10000` |

Deux réglages méritent une explication.

**`--sondage-lobby`** est borné à 12 s parce que le serveur ne liste dans le lobby que les
sessions vues depuis moins de `ONLINE_THRESHOLD = 15` secondes : sonder plus lentement rendrait
le bot invisible une partie du temps. À 5 s, un bot au repos fait environ 17 000 requêtes par
jour — négligeable sur votre propre serveur, mais à garder en tête si vous en lancez plusieurs.

**`--reflexion-min`** est un plancher, pas une temporisation ajoutée. Au niveau Débutant le
moteur répond en une milliseconde, ce qui est déroutant en face ; au niveau Avancé il réfléchit
jusqu'à 5 secondes et le plancher ne s'applique jamais. Mettre `0` conserve la réponse
instantanée.

## Ce que le bot sait faire, et ce qu'il ne fait pas

Il accepte le défi le plus récent et **refuse** les autres, plutôt que de laisser des joueurs
patienter jusqu'à l'expiration du défi. Il libère sa session sur `SIGTERM`, pour ne pas traîner
dans le lobby une quinzaine de secondes après un redémarrage. Si sa session a été nettoyée côté
serveur — typiquement après une coupure réseau de plus de deux minutes — il se réenregistre
seul, avec un recul progressif qui évite de marteler le serveur.

Il ne réclame pas la nulle. C'est sans conséquence : le serveur la prononce de lui-même à la
cinquième répétition ou au 150ᵉ demi-coup, donc aucune partie ne peut s'éterniser.

**Il joue les deux couleurs.** La couleur est tirée au sort à la création de la partie, donc le
bot ouvre une fois sur deux. C'était à corriger : `api.php` donnait auparavant les Blancs au
joueur qui lance le défi, et le bot — qui ne défie jamais — n'aurait joué que les Noirs.

## Validation

```bash
bash test_bot.sh
```

Rien n'est simulé : le script démarre un vrai `api.php` sous `php -S` avec une base vierge,
lance le binaire du bot tel qu'il sera installé, puis un client adverse qui l'attend dans le
lobby, le défie et joue cinq coups. Il vérifie que le bot apparaît dans la liste des joueurs,
accepte le défi tout seul, répond à chaque coup, revient au lobby à la fin de la partie et
s'arrête proprement sur `SIGTERM`.
