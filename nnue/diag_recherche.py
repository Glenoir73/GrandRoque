#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Diagnostic de la recherche : quel élagage coupe les bons coups ?

Sur des suites de positions à solution connue (suites/sts.epd : 1 500 positions STS, avec des points
par coup ; suites/tactique.epd : 389 positions tactiques difficiles), chaque configuration du moteur
cherche avec le même budget de nœuds. Pour chacune :
  - score STS (points obtenus / points possibles, le meilleur coup vaut 10) ou % de positions résolues ;
  - nœuds pour trouver : nœuds au moment où le moteur adopte DÉFINITIVEMENT le bon coup (moyenne
    géométrique sur les positions résolues par TOUTES les configurations, pour comparer à égalité).
Une configuration qui désactive un élagage et résout nettement plus de positions (ou plus vite en
nœuds) désigne un élagage qui écarte les bons coups.

  ~/venv-echecs/bin/python diag_recherche.py suites/tactique.epd --noeuds 200000 --processus 20
  ~/venv-echecs/bin/python diag_recherche.py suites/sts.epd --noeuds 100000 \
      --configs "base=" "sansRFP=Desactiver=2" "sansLMR=Desactiver=16384"
  (--moteur pour un autre exécutable ; --reference "sf=/usr/games/stockfish" pour comparer)

Configurations par défaut : la version actuelle, puis chaque élagage désactivé un à un.
Mettre la génération en pause pendant la mesure.
"""
import argparse
import math
import os
import re
import sys
import time
from multiprocessing import Pool

import chess
import chess.engine

CONFIGS_DEFAUT = [
    ("base", ""),
    ("sansRFP", "Desactiver=2"),
    ("sansNul", "Desactiver=32768"),
    ("sansLMR", "Desactiver=16384"),
    ("sansFutQs", "Desactiver=8192"),
    ("sansSEEqs", "Desactiver=65536"),
    ("sansFutil", "FutCalme=0"),
    ("sansLMP", "Lmp=0"),
    ("sansSEE", "SeeElag=0"),
    ("sansSing", "Singuliere=0"),
    ("sansCut", "CutNode=0"),
    ("sansEvalTT", "EvalTT=0"),
]


def lire_suite(chemin):
    """Liste de (fen, {coup uci: points}) ; points STS si présents (c8/c9), sinon bm = 10."""
    pos = []
    for ligne in open(chemin, encoding="utf-8", errors="replace"):
        ligne = ligne.strip()
        if not ligne or ligne.startswith("#"):
            continue
        champs = ligne.split()
        fen = " ".join(champs[:4])
        try:
            b = chess.Board(fen)
        except ValueError:
            continue
        points = {}
        m8, m9 = re.search(r'c8 "([^"]*)"', ligne), re.search(r'c9 "([^"]*)"', ligne)
        if m8 and m9:
            for p, u in zip(m8.group(1).split(), m9.group(1).split()):
                points[u] = int(p)
        else:
            mb = re.search(r"\bbm ([^;]+)", ligne)
            if not mb:
                continue
            for c in mb.group(1).split():
                c = c.strip().rstrip(";")
                try:
                    mv = chess.Move.from_uci(c) if re.fullmatch(r"[a-h][1-8][a-h][1-8][qrbn]?", c) else b.parse_san(c)
                except ValueError:
                    mv = None
                if mv and mv in b.legal_moves:
                    points[mv.uci()] = 10
        if points:
            pos.append((b.fen(), points))
    return pos


_moteurs = {}


def options(chaine):
    o = {}
    for x in chaine.split():
        k, _, v = x.partition("=")
        o[k] = int(v) if v.lstrip("-").isdigit() else v
    return o


def travail(t):
    nom, chemin, opts, fen, noeuds, prof = t
    if nom not in _moteurs:
        e = chess.engine.SimpleEngine.popen_uci(chemin)
        if opts:
            e.configure(options(opts))
        _moteurs[nom] = e
    e = _moteurs[nom]
    b = chess.Board(fen)
    dernier, adopte, n_fin = None, None, 0
    limite = chess.engine.Limit(depth=prof) if prof else chess.engine.Limit(nodes=noeuds)
    with e.analysis(b, limite, game=object()) as an:
        for info in an:
            n_fin = info.get("nodes", n_fin)
            pv = info.get("pv")
            if pv:
                c = pv[0].uci()
                if c != dernier:
                    dernier, adopte = c, info.get("nodes", 0)
        meilleur = an.wait().move
    coup = meilleur.uci() if meilleur else dernier
    return nom, fen, coup, adopte if coup == dernier else n_fin


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("suite")
    ap.add_argument("--noeuds", type=int, default=100000)
    ap.add_argument("--profondeur", type=int, default=0, help="profondeur fixe au lieu d'un budget de nœuds")
    ap.add_argument("--moteur", default=os.path.expanduser("~/echecs-uci"))
    ap.add_argument("--configs", nargs="*", help="nom=OPTION=valeur OPTION=valeur … (défaut : base + chaque élagage désactivé)")
    ap.add_argument("--reference", nargs="*", default=[], help="nom=chemin d'un autre moteur (options par défaut)")
    ap.add_argument("-n", type=int, default=0, help="nombre de positions (0 = toutes)")
    ap.add_argument("--processus", type=int, default=max(1, (os.cpu_count() or 2) - 2))
    a = ap.parse_args()

    pos = lire_suite(a.suite)
    if a.n:
        pos = pos[:a.n]
    if a.configs:
        configs = [(c.split("=", 1)[0], c.split("=", 1)[1] if "=" in c else "") for c in a.configs]
    else:
        configs = CONFIGS_DEFAUT
    moteurs = [(nom, a.moteur, opts) for nom, opts in configs]
    moteurs += [(r.split("=", 1)[0], os.path.expanduser(r.split("=", 1)[1]), "") for r in a.reference]
    print(f"{len(pos)} positions, {a.noeuds} nœuds, {len(moteurs)} configurations, {a.processus} processus")
    points_max = sum(max(p.values()) for _, p in pos)
    taches = [(nom, ch, op, fen, a.noeuds, a.profondeur) for nom, ch, op in moteurs for fen, _ in pos]
    res = {}
    t0 = time.time()
    with Pool(a.processus) as pool:
        for i, (nom, fen, coup, n) in enumerate(pool.imap_unordered(travail, taches, chunksize=8), 1):
            res[(nom, fen)] = (coup, n)
            if i % 200 == 0 or i == len(taches):
                print(f"\r  {i}/{len(taches)} ({time.time() - t0:.0f} s)", end="", flush=True)
    print("\n")
    pts = dict(pos)
    resolu = {nom: {fen for fen, p in pos if res[(nom, fen)][0] in p and p[res[(nom, fen)][0]] == max(p.values())}
              for nom, _, _ in moteurs}
    communs = set.intersection(*resolu.values()) if resolu else set()
    print(f"{'configuration':<14}{'score':>9}{'résolues':>10}{'nœuds pour trouver':>20}   (moyenne géométrique sur {len(communs)} positions résolues par toutes)")
    base = None
    for nom, _, opts in moteurs:
        score = sum(pts[fen].get(res[(nom, fen)][0], 0) for fen, _ in pos)
        ns = [max(1, res[(nom, fen)][1] or 1) for fen in communs]
        geo = math.exp(sum(math.log(x) for x in ns) / len(ns)) if ns else float("nan")
        if base is None:
            base = (score, len(resolu[nom]), geo)
        d = f"  ({score - base[0]:+d} pts, {len(resolu[nom]) - base[1]:+d}, × {geo / base[2]:.2f})" if nom != moteurs[0][0] else ""
        print(f"{nom:<14}{100 * score / points_max:>8.1f}%{len(resolu[nom]):>10}{geo:>20.0f}{d}   {opts}")


if __name__ == "__main__":
    main()
