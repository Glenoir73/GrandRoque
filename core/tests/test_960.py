#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""test_960.py - Compare la génération de coups Chess960 du moteur (test_960) à python-chess.

    python3 test_960.py <binaire test_960> [positions par départ] [graine]

Pour chacune des 960 positions de départ, des parties aléatoires (python-chess, roque joué de
préférence quand il est possible) ; à chaque position visitée, la liste des coups légaux du moteur
(notation UCI « le roi prend sa tour ») doit être exactement celle de python-chess. Puis perft(3)
sur un échantillon. Prérequis : pip install chess.
"""
import random
import subprocess
import sys

import chess

binaire = sys.argv[1]
par_depart = int(sys.argv[2]) if len(sys.argv) > 2 else 40
random.seed(int(sys.argv[3]) if len(sys.argv) > 3 else 1)

# Positions pièges : tour de roque qui masquait une attaque (Da1 après O-O-O), roi déjà sur sa
# case d'arrivée, tour déjà sur la sienne, roi et tour qui échangent leurs cases, roque à travers
# une case attaquée, prise de la tour de roque.
PIEGES = [
    "4r3/3k4/8/8/8/8/6PP/qR1K1R2 w KQ - 0 1",
    "1r2k1r1/8/8/8/8/8/8/1R2K1R1 w GBgb - 0 1",
    "4k3/8/8/8/8/8/8/5RKR w HF - 0 1",
    "2r1k3/8/8/8/8/8/8/R2K3R w HA - 0 1",
    "rk6/8/8/8/8/8/8/1KR5 w C - 0 1",
    "3k4/8/8/8/8/8/8/R1K3Rr w GA - 0 1",
    "1k6/8/8/8/8/6b1/8/KR6 w B - 0 1",
    "r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1",
    "1r4kr/8/8/8/8/8/8/1R4KR b HBhb - 0 1",
    "bqnb1rkr/pp3ppp/3ppn2/2p5/5P2/P2P4/NPP1P1PP/BQ1BNRKR w HFhf - 2 9",
]
fens = list(PIEGES)
for n in range(960):
    b = chess.Board.from_chess960_pos(n)
    for _ in range(par_depart):
        fens.append(b.shredder_fen())
        coups = list(b.legal_moves)
        if not coups:
            b = chess.Board.from_chess960_pos(n)
            continue
        roques = [m for m in coups if b.is_castling(m)]
        b.push(random.choice(roques) if roques and random.random() < 0.7 else random.choice(coups))

def moteur(mode, lignes, *args):
    r = subprocess.run([binaire, mode, *args], input="\n".join(lignes) + "\n", capture_output=True, text=True)
    return r.stdout.splitlines()

sortie = moteur("coups", fens)
erreurs = 0
avec_roque = 0
for fen, ligne in zip(fens, sortie):
    b = chess.Board(fen, chess960=True)
    attendu = sorted(m.uci() for m in b.legal_moves)
    if any(b.is_castling(m) for m in b.legal_moves):
        avec_roque += 1
    if ligne.split() != attendu:
        erreurs += 1
        if erreurs <= 10:
            print("ÉCART", fen)
            print("   moteur      :", " ".join(sorted(set(ligne.split()) - set(attendu))) or "-", "(en trop)")
            print("   python-chess:", " ".join(sorted(set(attendu) - set(ligne.split()))) or "-", "(manquants)")
print(f"coups légaux : {len(fens)} positions ({avec_roque} avec un roque possible), {erreurs} écarts")

def perft(b, d):
    if d == 0:
        return 1
    n = 0
    for m in b.legal_moves:
        b.push(m); n += perft(b, d - 1); b.pop()
    return n

echantillon = random.sample(fens, 60)
attendus = [perft(chess.Board(f, chess960=True), 3) for f in echantillon]
obtenus = moteur("perft", echantillon, "3")
ecarts_perft = sum(1 for a, o in zip(attendus, obtenus) if str(a) != o)
print(f"perft(3) : {len(echantillon)} positions, {ecarts_perft} écarts")
sys.exit(1 if erreurs or ecarts_perft else 0)
