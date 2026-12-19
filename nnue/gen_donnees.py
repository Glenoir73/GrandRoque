#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""
gen_donnees.py - Génère des positions notées par Stockfish pour entraîner le réseau NNUE.

PRINCIPE
    Chaque processus fait jouer Stockfish contre lui-même, à faible nombre de nœuds par coup,
    depuis une ouverture tirée au hasard (8 ou 9 demi-coups aléatoires). Chaque position
    « calme » de la partie est enregistrée avec la note de Stockfish et, une fois la partie
    finie, son résultat. Le réseau apprend un mélange des deux (voir nnue/README.md).

SORTIE
    Un fichier texte par processus, dans le format accepté par `bullet-utils convert --from text` :
        <FEN> | <score en centipions, point de vue des Blancs> | <1.0 / 0.5 / 0.0, point de vue des Blancs>

    Les fichiers sont complétés à chaque partie : on peut interrompre (Ctrl+C) et relancer, la
    génération reprend là où elle en était.

POSITIONS GARDÉES
    - pas d'échec au roi, pas de note de mat ;
    - le meilleur coup de Stockfish n'est ni une prise ni une promotion (position « calme ») :
      la note d'une position où une prise est en cours ne dit rien de son évaluation statique,
      or c'est précisément ce que le réseau doit apprendre ;
    - pas les demi-coups aléatoires de l'ouverture.

EXEMPLE
    python3 gen_donnees.py --stockfish ./stockfish --sortie donnees --positions 100000000
    (par défaut un processus par cœur logique moins un)

ADVERSAIRES ET NOTEUR (optionnels)
    --adversaires nom=chemin:nœuds …   le moteur de --stockfish (le « joueur ») joue chaque partie
        contre un adversaire tiré au hasard, couleur tirée au hasard. Pour garder aussi des parties
        du joueur contre lui-même, le mettre dans la liste (même chemin).
    --noteur chemin:nœuds   moteur qui note TOUTES les positions (défaut : le joueur lui-même).
        Indispensable avec des adversaires : chaque moteur a sa propre échelle de notes, il faut un
        seul noteur pour que les données soient cohérentes. Il décide aussi quelles positions sont
        « calmes » et quand adjuger la partie.
    --syzygy dossier   arrête la partie dès qu'il reste au plus --syzygy-pieces pièces (défaut 3,
        rois compris), avec le résultat exact des tables : sans cela, les finales triviales (roi +
        pion contre roi, roi + tour contre roi) se jouaient jusqu'au bout et revenaient des
        dizaines de fois dans les données (doublons), avec parfois un résultat faux.
    --livre fichier.epd|.pgn   ouvertures tirées d'un livre (position finale de chaque partie du
        PGN), suivies de --aleatoires demi-coups au hasard (défaut 2 avec un livre : à nœuds fixes
        les moteurs sont déterministes, la même ouverture avec les mêmes moteurs redonnerait
        exactement la même partie).
    Reprise des notes (défaut ; --sans-reprise pour l'ancien comportement) : la note d'une
        position est la valeur de celle qui suit le meilleur coup ; quand ce coup est joué, la
        position suivante reçoit la note opposée sans nouvelle recherche, et la suite de la
        variante principale du noteur sert au filtre « calme ». Contre un adversaire, le noteur
        ne cherche plus que ses propres coups (≈ 2 fois moins de recherches).
    Le bilan de chaque partie (adversaire, couleur, résultat) va dans parties_XX.log :
        python3 gen_donnees.py --bilan --sortie <dossier>
    donne les scores du joueur contre chaque adversaire, pour régler leurs nœuds (viser 40-60 %).

    Exemple : GrandRoque contre lui-même et deux moteurs de force proche, noté par Stockfish
        python3 gen_donnees.py --stockfish ~/gr-gen --noeuds 10000 \
            --adversaires soi=$HOME/gr-gen:10000 koivisto=$HOME/moteurs/koivisto:8000 \
                          halogen=$HOME/moteurs/halogen:8000 \
            --noteur $(which stockfish):5000 --livre 8moves_v3.pgn --sortie donnees_gr

Aucune dépendance hors de python-chess :  pip install chess
"""

import argparse
import multiprocessing as mp
import os
import random
import re
import signal
import subprocess
import sys
import time

import chess
import chess.pgn
import chess.syzygy

MAT = 100000            # score interne pour un mat annoncé


class Stockfish:
    """Dialogue UCI minimal, sans asyncio : bien plus léger que chess.engine pour des millions
    de petites recherches. Marche avec tout moteur UCI (le nom est historique)."""

    def __init__(self, chemin, hash_mo=16, noeuds=5000, nom=""):
        self.noeuds, self.nom = noeuds, nom
        self.p = subprocess.Popen([os.path.expanduser(chemin)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.DEVNULL, text=True, bufsize=1)
        self._envoyer("uci")
        # Le moteur annonce-t-il UCI_Chess960 ? Sinon, il ne joue que des parties classiques
        # (certains moteurs, Carp et Black Marlin par exemple, s'arrêtent sur une position 960).
        self.gere_960 = False
        while True:
            ligne = self.p.stdout.readline()
            if not ligne:
                raise RuntimeError(f"moteur arrêté : {self.nom}")
            if ligne.startswith("option name UCI_Chess960"):
                self.gere_960 = True
            if ligne.startswith("uciok"):
                break
        self._envoyer("setoption name Threads value 1")
        self._envoyer(f"setoption name Hash value {hash_mo}")
        self._envoyer("isready")
        self._attendre("readyok")

    def _envoyer(self, ligne):
        self.p.stdin.write(ligne + "\n")

    def _attendre(self, debut):
        while True:
            ligne = self.p.stdout.readline()
            if not ligne:
                raise RuntimeError(f"moteur arrêté : {self.nom}")
            if ligne.startswith(debut):
                return ligne

    def mode_960(self, actif):
        """Active ou coupe UCI_Chess960 (roques notés « le roi prend sa tour »)."""
        if getattr(self, "c960", False) != actif:
            self._envoyer(f"setoption name UCI_Chess960 value {'true' if actif else 'false'}")
            self.c960 = actif

    def nouvelle_partie(self):
        self._envoyer("ucinewgame")
        self._envoyer("isready")
        self._attendre("readyok")

    def chercher(self, fen, noeuds=None):
        """Renvoie (coup UCI, score du point de vue du camp au trait, en centipions ; ±MAT si mat).
        La variante principale de la dernière profondeur annoncée est gardée dans self.variante."""
        noeuds = noeuds or self.noeuds
        self._envoyer(f"position fen {fen}")
        self._envoyer(f"go nodes {noeuds}")
        score = 0
        self.variante = []
        while True:
            ligne = self.p.stdout.readline()
            if not ligne:
                raise RuntimeError(f"moteur arrêté : {self.nom}")
            if ligne.startswith("info") and " score " in ligne and "upperbound" not in ligne \
                    and "lowerbound" not in ligne:
                # Lecture tolérante : certains moteurs collent parfois deux lignes (« cp 0info … »,
                # vu le 16 décembre 2026). On lit le nombre en tête du mot, et une ligne illisible
                # est ignorée au lieu d'arrêter le processus.
                t = ligne.split()
                i = t.index("score")
                n = re.match(r"-?\d+", t[i + 2]) if i + 2 < len(t) else None
                if (n is None or n.group() != t[i + 2]) and getattr(self, "collees", 0) < 3:
                    self.collees = getattr(self, "collees", 0) + 1     # signalé 3 fois au plus
                    print(f"[{self.nom}] ligne UCI mal formée : {ligne.strip()[:160]}",
                          file=sys.stderr, flush=True)
                if n is None:
                    t = []
                elif t[i + 1] == "cp":
                    score = int(n.group())
                elif t[i + 1] == "mate":
                    score = MAT if int(n.group()) > 0 else -MAT
                if t:
                    self.variante = t[t.index("pv") + 1:] if "pv" in t else []
            if "bestmove" in ligne:      # aussi collé au bout d'une ligne info
                return ligne[ligne.index("bestmove"):].split()[1], score

    def fermer(self):
        try:
            self._envoyer("quit")
            self.p.wait(timeout=2)
        except Exception:
            self.p.kill()


def ouverture(rng, livre, aleatoires, c960=False):
    """Position de départ : une entrée du livre (s'il y en a un) puis des demi-coups au hasard.
    Sans livre : 8 ou 9 demi-coups au hasard (le nombre impair donne aussi des positions avec les
    Noirs au trait au début de la partie notée). Chess960 : une des 960 positions de départ, puis
    4 ou 5 demi-coups au hasard (le départ suffit à varier). None si la partie est finie avant de
    commencer."""
    if c960:
        plateau = chess.Board.from_chess960_pos(rng.randrange(960))
        plateau.chess960 = True
        n = rng.choice((4, 5))
    else:
        plateau = chess.Board(rng.choice(livre)) if livre else chess.Board()
        n = aleatoires if livre else rng.choice((8, 9))
    for _ in range(n):
        coups = list(plateau.legal_moves)
        if not coups:
            return None
        plateau.push(rng.choice(coups))
    return None if plateau.is_game_over() else plateau


def resultat_tables(tb, plateau, pieces_max):
    """Résultat Blancs (1 / 0,5 / 0) donné par les tables Syzygy, ou None si la position n'y est
    pas (trop de pièces, roques encore possibles, table absente). Gain « maudit » ou perte
    « bénie » (règle des 50 coups) = nulle."""
    if tb is None or chess.popcount(plateau.occupied) > pieces_max or plateau.castling_rights:
        return None
    try:
        wdl = tb.probe_wdl(plateau)
    except (KeyError, chess.syzygy.MissingTableError):
        return None
    trait = 1.0 if wdl == 2 else 0.0 if wdl == -2 else 0.5
    return trait if plateau.turn == chess.WHITE else 1.0 - trait


def jouer_partie(blancs, noirs, noteur, rng, livre=None, aleatoires=0, tb=None, tb_pieces=3,
                 reprise=True, stats=None, c960=False):
    """Joue une partie et renvoie la liste des lignes (sans résultat) et le résultat Blancs.
    Toutes les notes viennent du noteur ; si le moteur au trait EST le noteur, sa recherche sert
    aux deux (une seule recherche). Reprise (défaut) : la note d'une position P est la valeur de
    la position P' qui suit le meilleur coup m1 ; si m1 est joué, P' reçoit donc la note −note(P)
    sans nouvelle recherche, et son « meilleur coup » (filtre des positions calmes) est le coup
    suivant de la variante principale du noteur (m2). Contre un adversaire, le noteur ne cherche
    plus que ses propres coups : environ deux fois moins de recherches. Le noteur doit afficher sa
    variante principale complète (GrandRoque depuis la version 8.2, Stockfish). Avec des tables Syzygy (tb), la partie s'arrête dès qu'il
    reste au plus tb_pieces pièces, avec le résultat exact des tables : ces finales triviales
    (roi + pion contre roi…) revenaient sinon des dizaines de fois dans les données.
    c960 : partie de Chess960 (moteurs en UCI_Chess960) ; les positions sont écrites sans droits
    de roque (le réseau ne les lit pas), donc en FEN ordinaire."""
    # Chess960 seulement si les trois moteurs le gèrent (sinon : partie classique)
    if c960 and not all(getattr(m, "gere_960", False) for m in (blancs, noirs, noteur)):
        c960 = False
    plateau = ouverture(rng, livre, aleatoires, c960)
    if plateau is None:
        return [], None

    for m in {id(x): x for x in (blancs, noirs, noteur)}.values():
        m.mode_960(c960)
        m.nouvelle_partie()
    # FEN envoyée aux moteurs : en Chess960, Shredder-FEN (colonnes des tours : HAha, BGbg…) ;
    # l'X-FEN de python-chess (KQkq même pour des tours hors de a/h) fait planter certains
    # moteurs (Black Marlin 9 : InvalidCastlingRights).
    ecrire_fen = (lambda b: b.fen(shredder=True)) if c960 else (lambda b: b.fen())
    _, s = noteur.chercher(ecrire_fen(plateau))
    if abs(s) > 300:            # ouverture déjà perdue : partie sans intérêt
        return [], None

    positions = []              # (fen, score Blancs)
    gagne_suite = 0             # demi-coups consécutifs avec |score| >= 1000
    nulle_suite = 0             # demi-coups consécutifs avec |score| <= 10 (après le 80e)
    resultat = None
    demi = 0

    suite = None   # (FEN attendue, score pour le camp au trait, meilleur coup) tirés de la recherche précédente
    while True:
        if plateau.is_checkmate():
            resultat = 0.0 if plateau.turn == chess.WHITE else 1.0
            break
        # is_repetition(3) plutôt que can_claim_draw() : ce dernier essaie aussi chaque coup légal
        # pour voir s'il mènerait à une répétition, ce qui coûtait ~6 % du temps total.
        if plateau.is_stalemate() or plateau.is_insufficient_material() \
                or plateau.is_repetition(3) or plateau.halfmove_clock >= 100:
            resultat = 0.5
            break
        if demi >= 400:
            resultat = 0.5
            break
        r_tb = resultat_tables(tb, plateau, tb_pieces)
        if r_tb is not None:
            resultat = r_tb
            break

        fen = ecrire_fen(plateau)
        trait = blancs if plateau.turn == chess.WHITE else noirs
        if suite is not None and suite[0] == fen and trait is not noteur:
            # Note reprise de la recherche précédente du noteur : pas de nouvelle recherche
            _, score, coup_noteur = suite
            noteur.variante = []          # cette variante a servi
            coup_uci = trait.chercher(fen)[0]
            if stats is not None:
                stats["reprises"] = stats.get("reprises", 0) + 1
        else:
            coup_noteur, score = noteur.chercher(fen)
            coup_uci = coup_noteur if trait is noteur else trait.chercher(fen)[0]
            if stats is not None:
                stats["recherches"] = stats.get("recherches", 0) + 1
        # parse_uci : roques en notation classique ou 960 selon le plateau ; un coup illégal
        # (moteur sans UCI_Chess960, par exemple) abandonne la partie
        try:
            coup = plateau.parse_uci(coup_uci)
            meilleur = plateau.parse_uci(coup_noteur)
        except ValueError:
            return [], None
        score_blancs = score if plateau.turn == chess.WHITE else -score
        # Préparer la reprise pour la position suivante : le coup joué est m1 de la variante du
        # noteur, qui prévoit aussi la réponse m2 ; note de mat exclue (la distance change).
        suite = None
        variante = getattr(noteur, "variante", [])
        if reprise and coup_uci == coup_noteur and abs(score) < MAT and len(variante) >= 2 \
                and variante[0] == coup_uci:
            apres = plateau.copy(stack=False)
            apres.push(coup)
            try:
                apres.parse_uci(variante[1])          # légal dans la position suivante ?
                suite = (ecrire_fen(apres), -score, variante[1])
            except ValueError:
                pass

        # « Calme » selon le noteur : son meilleur coup n'est ni une prise ni une promotion
        calme = (not plateau.is_check()
                 and not plateau.is_capture(meilleur)
                 and meilleur.promotion is None
                 and abs(score) < MAT)
        if calme:
            if c960:   # droits de roque retirés : FEN ordinaire, lisible par tous les outils
                champs = fen.split(" ")
                champs[2] = "-"
                positions.append((" ".join(champs), score_blancs))
            else:
                positions.append((fen, score_blancs))

        # Adjudication : une partie gagnée n'apprend plus grand-chose au réseau
        if abs(score) >= 1000:
            gagne_suite += 1
            if gagne_suite >= 6:
                resultat = 1.0 if score_blancs > 0 else 0.0
                break
        else:
            gagne_suite = 0
        if demi >= 80 and abs(score) <= 10:
            nulle_suite += 1
            if nulle_suite >= 10:
                resultat = 0.5
                break
        else:
            nulle_suite = 0

        plateau.push(coup)
        demi += 1

    return positions, resultat


def analyser_spec(spec, defaut_noeuds):
    """« chemin:nœuds » ou « chemin » → (chemin, nœuds)."""
    chemin, _, n = spec.rpartition(":")
    if chemin and n.isdigit():
        return os.path.expanduser(chemin), int(n)
    return os.path.expanduser(spec), defaut_noeuds


def lire_livre(chemin):
    """FEN de départ : une par ligne (EPD) ou la position finale de chaque partie (PGN)."""
    fens = []
    if chemin.lower().endswith(".pgn"):
        with open(chemin, encoding="utf-8", errors="replace") as f:
            while (partie := chess.pgn.read_game(f)) is not None:
                b = partie.end().board()
                if not b.is_game_over():
                    fens.append(b.fen())
    else:
        with open(chemin, encoding="utf-8", errors="replace") as f:
            for ligne in f:
                ligne = ligne.strip()
                if ligne and not ligne.startswith("#"):
                    b = chess.Board()
                    try:
                        b.set_epd(ligne)
                    except ValueError:
                        b = chess.Board(ligne)
                    fens.append(b.fen())
    return fens


def compter_lignes(chemin):
    if not os.path.exists(chemin):
        return 0
    with open(chemin, "rb") as f:
        return sum(buf.count(b"\n") for buf in iter(lambda: f.read(1 << 20), b""))


class Moteurs:
    """Les moteurs d'un processus : le joueur, ses adversaires et le noteur (une seule instance par
    couple chemin/nœuds). Relance tout si un moteur s'arrête."""

    def __init__(self, args):
        self.args = args
        self.demarrer()

    def _moteur(self, nom, chemin, noeuds):
        cle = (chemin, noeuds)
        if cle not in self.par_cle:
            self.par_cle[cle] = Stockfish(chemin, self.args.hash, noeuds, nom)
        return self.par_cle[cle]

    def demarrer(self):
        a = self.args
        self.par_cle = {}
        self.joueur = self._moteur("joueur", os.path.expanduser(a.stockfish), a.noeuds)
        self.adversaires = [(nom, self._moteur(nom, ch, n)) for nom, ch, n in a.adv]
        self.noteur = self._moteur("noteur", *a.note) if a.note else self.joueur

    def fermer(self):
        for m in self.par_cle.values():
            m.fermer()

    def relancer(self):
        for m in self.par_cle.values():
            try:
                m.p.kill()
            except Exception:
                pass
        self.demarrer()


def travailleur(num, args, quota, compteur, prets):
    signal.signal(signal.SIGINT, signal.SIG_IGN)       # Ctrl+C est géré par le processus principal
    chemin = os.path.join(args.sortie, f"donnees_{num:02d}.txt")
    deja = compter_lignes(chemin)
    with compteur.get_lock():
        compteur.value += deja
    with prets.get_lock():
        prets.value += 1               # positions déjà présentes comptées (voir main)
    # Graine propre à (graine, processus, lignes déjà écrites) : différente à chaque reprise et
    # pour chaque processus. Une chaîne est hachée (SHA-512) par Python, donc aucune coïncidence
    # possible ; l'ancienne somme graine*1000 + num + deja pouvait donner la même graine à deux
    # processus (p. ex. num 0 avec deja = N+5 et num 5 avec deja = N), qui jouaient alors les
    # mêmes parties.
    rng = random.Random(f"{args.graine}-{num}-{deja}")
    m = Moteurs(args)
    tb = None
    if args.syzygy:
        tb = chess.syzygy.open_tablebase(os.path.expanduser(args.syzygy))
    bilan = open(os.path.join(args.sortie, f"parties_{num:02d}.log"), "a") if args.adv else None
    stats = {}                         # recherches du noteur / notes reprises (voir jouer_partie)
    parties = 0
    try:
        with open(chemin, "a") as f:
            while deja < quota:
                if m.adversaires:
                    nom, adv = rng.choice(m.adversaires)
                    joueur_blanc = rng.random() < 0.5
                    blancs, noirs = (m.joueur, adv) if joueur_blanc else (adv, m.joueur)
                else:
                    nom, blancs, noirs = None, m.joueur, m.joueur
                try:
                    positions, resultat = jouer_partie(blancs, noirs, m.noteur, rng,
                                                       args.ouvertures, args.aleatoires,
                                                       tb, args.syzygy_pieces,
                                                       not args.sans_reprise, stats,
                                                       rng.random() < args.chess960)
                except (RuntimeError, ValueError, IndexError) as e:
                    # Sortie de moteur inattendue : on relance les moteurs plutôt que de perdre le
                    # processus (la partie en cours est abandonnée).
                    print(f"[{num:02d}] {type(e).__name__} : {e} : moteurs relancés",
                          file=sys.stderr, flush=True)
                    m.relancer()
                    continue
                parties += 1
                if num == 0 and parties % 200 == 0:
                    r, q = stats.get("recherches", 0), stats.get("reprises", 0)
                    print(f"[00] notes reprises sans recherche : {q} sur {r + q} "
                          f"({100 * q / max(1, r + q):.0f} %)", flush=True)
                if resultat is None or not positions:
                    continue
                r = "1.0" if resultat == 1.0 else "0.0" if resultat == 0.0 else "0.5"
                f.write("".join(f"{fen} | {s} | {r}\n" for fen, s in positions))
                f.flush()
                if bilan:
                    pts = resultat if joueur_blanc else 1.0 - resultat
                    bilan.write(f"{nom} {'b' if joueur_blanc else 'n'} {pts}\n")
                    bilan.flush()
                deja += len(positions)
                with compteur.get_lock():
                    compteur.value += len(positions)
    finally:
        m.fermer()
        if bilan:
            bilan.close()
        if tb is not None:
            tb.close()


def afficher_bilan(dossier):
    """Score du joueur contre chaque adversaire, d'après les parties_XX.log."""
    import glob
    import math
    stats = {}
    for chemin in glob.glob(os.path.join(dossier, "parties_*.log")):
        with open(chemin) as f:
            for ligne in f:
                t = ligne.split()
                if len(t) == 3:
                    st = stats.setdefault(t[0], [0, 0, 0])      # gains, nulles, défaites
                    st[{"1.0": 0, "0.5": 1, "0.0": 2}[t[2]]] += 1
    if not stats:
        sys.exit(f"aucun parties_*.log dans {dossier}")
    print(f"{'adversaire':<14}{'parties':>9}{'+':>8}{'=':>8}{'-':>8}{'score':>9}{'Elo joueur':>12}")
    for nom, (g, n, d) in sorted(stats.items()):
        t = g + n + d
        sc = (g + n / 2) / t
        elo = -400 * math.log10(1 / sc - 1) if 0 < sc < 1 else float("inf") * (1 if sc else -1)
        print(f"{nom:<14}{t:>9}{g:>8}{n:>8}{d:>8}{100 * sc:>8.1f}%{elo:>+12.0f}")


def main():
    ap = argparse.ArgumentParser(description="Génère des positions notées (format texte de bullet).")
    ap.add_argument("--stockfish", help="chemin du moteur qui joue (Stockfish, GrandRoque…)")
    ap.add_argument("--sortie", default="donnees", help="dossier de sortie (défaut : donnees)")
    ap.add_argument("--positions", type=int, default=100_000_000, help="nombre total de positions visé")
    ap.add_argument("--processus", type=int, default=max(1, (os.cpu_count() or 2) - 1),
                    help="processus en parallèle (défaut : cœurs logiques - 1)")
    ap.add_argument("--noeuds", type=int, default=5000, help="nœuds par coup pour Stockfish (défaut : 5000)")
    ap.add_argument("--hash", type=int, default=16, help="table de hachage par Stockfish, en Mo")
    ap.add_argument("--graine", type=int, default=1)
    ap.add_argument("--adversaires", nargs="+", default=[], metavar="NOM=CHEMIN:NŒUDS",
                    help="adversaires du joueur (voir l'en-tête du fichier)")
    ap.add_argument("--noteur", metavar="CHEMIN:NŒUDS",
                    help="moteur qui note toutes les positions (défaut : le joueur)")
    ap.add_argument("--livre", help="ouvertures : fichier .epd (une FEN par ligne) ou .pgn")
    ap.add_argument("--aleatoires", type=int, default=2,
                    help="demi-coups au hasard après l'ouverture du livre (défaut 2)")
    ap.add_argument("--syzygy", metavar="DOSSIER",
                    help="tables Syzygy : la partie s'arrête avec le résultat exact des tables "
                         "dès qu'il reste au plus --syzygy-pieces pièces")
    ap.add_argument("--syzygy-pieces", type=int, default=3,
                    help="pièces au plus, rois compris, pour arrêter la partie (défaut 3)")
    ap.add_argument("--chess960", type=float, default=0.1, metavar="PART",
                    help="part des parties jouées en Chess960 (défaut 0,1 : positions plus variées, "
                         "réseau plus robuste ; 0 pour des jeux de validation comparables aux anciens)")
    ap.add_argument("--sans-reprise", action="store_true",
                    help="le noteur cherche chaque position, même quand la note se déduit de sa "
                         "recherche précédente (voir jouer_partie)")
    ap.add_argument("--bilan", action="store_true",
                    help="affiche le score du joueur contre chaque adversaire et s'arrête")
    args = ap.parse_args()

    if args.bilan:
        afficher_bilan(args.sortie)
        return
    if not args.stockfish:
        sys.exit("--stockfish (le moteur qui joue) est obligatoire")
    args.adv = []
    for spec in args.adversaires:
        nom, egal, reste = spec.partition("=")
        if not egal:
            sys.exit(f"adversaire « {spec} » : forme attendue nom=chemin:nœuds")
        args.adv.append((nom, *analyser_spec(reste, args.noeuds)))
    args.note = analyser_spec(args.noteur, 5000) if args.noteur else None
    if args.adv and not args.note:
        print("Attention : pas de --noteur, le joueur note aussi les positions de ses adversaires.",
              flush=True)
    for chemin in [args.stockfish] + [c for _, c, _ in args.adv] + ([args.note[0]] if args.note else []):
        if not os.access(os.path.expanduser(chemin), os.X_OK):
            sys.exit(f"moteur introuvable ou non exécutable : {chemin}")
    if args.syzygy and not os.path.isdir(os.path.expanduser(args.syzygy)):
        sys.exit(f"dossier Syzygy introuvable : {args.syzygy}")
    args.ouvertures = lire_livre(args.livre) if args.livre else None
    if args.livre:
        print(f"{len(args.ouvertures)} ouvertures lues dans {args.livre}", flush=True)

    os.makedirs(args.sortie, exist_ok=True)
    quota = (args.positions + args.processus - 1) // args.processus
    compteur = mp.Value("q", 0)
    prets = mp.Value("i", 0)
    procs = [mp.Process(target=travailleur, args=(i, args, quota, compteur, prets), daemon=True)
             for i in range(args.processus)]
    for p in procs:
        p.start()

    objectif = f"{args.positions:,}".replace(",", " ")
    print(f"{args.processus} processus, {args.noeuds} nœuds par coup, objectif {objectif} positions", flush=True)
    if args.adv:
        print("adversaires : " + ", ".join(f"{n} ({k} nœuds)" for n, _, k in args.adv), flush=True)
    if args.note:
        print(f"noteur : {args.note[0]} à {args.note[1]} nœuds", flush=True)
    # Attendre que chaque processus ait compté les lignes déjà présentes (reprise) : sur de gros
    # fichiers cela prend plusieurs secondes, et la vitesse affichée serait sinon faussée.
    while prets.value < args.processus and any(p.is_alive() for p in procs):
        time.sleep(0.5)
    depart = compteur.value
    debut = time.time()
    historique = [(debut, depart)]   # pour la vitesse récente (fenêtre glissante de 10 min)
    try:
        while any(p.is_alive() for p in procs):
            time.sleep(30)
            maintenant, n = time.time(), compteur.value
            historique.append((maintenant, n))
            while len(historique) > 2 and maintenant - historique[1][0] >= 600:
                historique.pop(0)
            t0, n0 = historique[0]
            recente = (n - n0) / max(maintenant - t0, 1)
            moyenne = (n - depart) / max(maintenant - debut, 1)
            reste = (args.positions - n) / recente / 3600 if recente > 0 else float("inf")
            print(f"{n:>13,} positions  {recente:6.0f}/s (10 min)  {moyenne:6.0f}/s (moyenne)  reste ≈ {reste:5.1f} h"
                  .replace(",", " "), flush=True)
    except KeyboardInterrupt:
        print("\nArrêt demandé : les fichiers sont complets jusqu'à la dernière partie finie. "
              "Relancer la même commande pour reprendre.", flush=True)
        for p in procs:
            p.terminate()
        sys.exit(0)
    print("Terminé.", flush=True)


if __name__ == "__main__":
    main()
