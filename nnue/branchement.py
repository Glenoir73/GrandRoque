#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""
branchement.py - Compare le facteur de branchement effectif de moteurs UCI (GrandRoque, Stockfish…).

Chaque moteur cherche à profondeur fixe (« go depth N », un fil, 16 Mo, table neuve) les 12
positions du bench de GrandRoque. Pour chaque itération, on relève les nœuds cumulés annoncés
(« info depth d … nodes n ») et on en fait la somme sur les positions. Le facteur de branchement
à la profondeur d est le rapport nœuds(d) / nœuds(d-1) : combien de fois plus de nœuds coûte un
demi-coup de plus. Plus il est bas, plus la recherche élague (bon tri des coups + réductions).

Attention : la « profondeur » n'a pas le même sens d'un moteur à l'autre (Stockfish réduit bien
plus). Le facteur de branchement compare l'agressivité de l'élagage, pas la qualité de la
recherche : c'est le match qui juge. Comparer aussi les nœuds totaux à une profondeur donnée.

    python3 branchement.py --moteurs gr=$HOME/echecs-uci sf=/usr/games/stockfish --profondeur 13
"""

import argparse
import math
import os
import subprocess

POSITIONS = [
    "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
    "r1bqkb1r/pppp1ppp/2n2n2/4p3/2B1P3/5N2/PPPP1PPP/RNBQK2R w KQkq - 4 4",
    "r2q1rk1/pp2bppp/2n1pn2/3p4/3P4/2NBPN2/PP3PPP/R2Q1RK1 w - - 0 10",
    "8/5pk1/6p1/3P4/2p5/2P3P1/5PK1/8 w - - 0 40",
    "1k1r1b1r/3q1p2/p2p4/PppB1p1p/4P3/1R1Q3P/1PP2PP1/5RK1 w - b6 0 1",
    "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10",
    "6k1/5ppp/8/8/8/8/5PPP/3R2K1 w - - 0 1",
    "r1b2rk1/2q1bppp/p2ppn2/1p6/3BPP2/2N2B2/PPPQ2PP/2KR3R w - - 0 13",
    "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
    "4rrk1/pp1n3p/3q2pQ/2p1pb2/2PP4/2P3N1/P2B2PP/4RRK1 b - - 7 19",
    "2r3k1/1q3ppp/p3p3/1p1bP3/3B4/P1Q5/1PP2PPP/3R2K1 w - - 0 25",
    "8/8/1p1k4/p1p5/P1P1K3/1P6/8/8 w - - 0 50",
]


def mesurer(chemin, profondeur):
    """Nœuds cumulés par profondeur, sommés sur les positions."""
    p = subprocess.Popen([os.path.expanduser(chemin)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                         stderr=subprocess.DEVNULL, text=True, bufsize=1)

    def envoyer(l):
        p.stdin.write(l + "\n")

    def attendre(mot):
        while True:
            l = p.stdout.readline()
            if not l:
                raise RuntimeError(f"{chemin} s'est arrêté")
            if l.startswith(mot):
                return

    envoyer("uci"); attendre("uciok")
    envoyer("setoption name Threads value 1")
    envoyer("setoption name Hash value 16")
    total = [0] * (profondeur + 1)
    for fen in POSITIONS:
        envoyer("setoption name Clear Hash")
        envoyer("ucinewgame"); envoyer("isready"); attendre("readyok")
        envoyer(f"position fen {fen}")
        envoyer(f"go depth {profondeur}")
        parprof = {}
        while True:
            l = p.stdout.readline()
            if not l:
                raise RuntimeError(f"{chemin} s'est arrêté")
            t = l.split()
            if t and t[0] == "info" and "depth" in t and "nodes" in t and "currmove" not in t:
                try:
                    d = int(t[t.index("depth") + 1])
                    n = int(t[t.index("nodes") + 1])
                except (ValueError, IndexError):
                    continue
                if d <= profondeur:
                    parprof[d] = max(parprof.get(d, 0), n)     # dernière ligne de l'itération
            elif t and t[0] == "bestmove":
                break
        # Une itération absente (position résolue avant) reprend les nœuds de la précédente
        dernier = 0
        for d in range(1, profondeur + 1):
            dernier = parprof.get(d, dernier)
            total[d] += dernier
    envoyer("quit")
    try:
        p.wait(timeout=2)
    except subprocess.TimeoutExpired:
        p.kill()
    return total


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[1])
    ap.add_argument("--moteurs", nargs="+", required=True, metavar="NOM=CHEMIN")
    ap.add_argument("--profondeur", type=int, default=13)
    a = ap.parse_args()
    P = a.profondeur
    debut = max(2, P - 7)
    print(f"{'moteur':<10}" + "".join(f"{'p' + str(d):>7}" for d in range(debut, P + 1))
          + f"{'moyenne':>9}{'nœuds p' + str(P):>14}")
    for spec in a.moteurs:
        nom, _, chemin = spec.partition("=")
        t = mesurer(chemin, P)
        cases = "".join(f"{t[d] / t[d - 1]:>7.2f}" if t[d - 1] else f"{'-':>7}" for d in range(debut, P + 1))
        moy = (t[P] / t[P - 5]) ** (1 / 5) if P > 5 and t[P - 5] else float("nan")
        print(f"{nom:<10}{cases}{moy:>9.2f}{t[P]:>14,}".replace(",", " "), flush=True)
    print(f"\nmoyenne : géométrique sur p{P - 4}-p{P} ; nœuds p{P} : total des 12 positions.")


if __name__ == "__main__":
    main()
