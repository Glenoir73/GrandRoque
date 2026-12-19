#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# vitesse.sh - Compare la vitesse (nœuds/s) de deux binaires du moteur, joués N fois chacun en
# alternance (A, B, A, B…) sur un même cœur, puis médiane et maximum : l'alternance et la médiane
# atténuent les variations de la machine (fréquence, autres programmes). Machine au repos de
# préférence (pas de SPSA ni de match en cours).
#
#   ./vitesse.sh <binaire A> <binaire B> [N]            bench (table de 16 Mo), N = 10 par défaut
#   HASH=512 ./vitesse.sh <A> <B> [N]                   table de 512 Mo, 3 positions à profondeur
#                                                       PROF (21 par défaut) : proche d'une vraie
#                                                       partie (accès mémoire de la grande table)
# COEUR=3 choisit le cœur (1 par défaut). Les deux binaires doivent chercher les mêmes nœuds (même
# recherche) : sinon la comparaison n'a pas de sens, et le script le signale.
set -euo pipefail
A=${1:?binaire A}; B=${2:?binaire B}; N=${3:-10}
COEUR=${COEUR:-1} HASH=${HASH:-0} PROF=${PROF:-21} exec python3 - "$A" "$B" "$N" <<'PY'
import os, statistics, subprocess, sys
a, b, n = sys.argv[1], sys.argv[2], int(sys.argv[3])
coeur, hash_, prof = os.environ["COEUR"], int(os.environ["HASH"]), int(os.environ["PROF"])
FENS = ["r2q1rk1/pp2bppp/2n1pn2/3p4/3P4/2NBPN2/PP3PPP/R2Q1RK1 w - - 0 10",
        "r1b2rk1/2q1bppp/p2ppn2/1p6/3BPP2/2N2B2/PPPQ2PP/2KR3R w - - 0 13",
        "8/5pk1/6p1/3P4/2p5/2P3P1/5PK1/8 w - - 0 40"]

def mesure(binaire):
    if not hash_:
        sortie = subprocess.run(["taskset", "-c", coeur, binaire, "bench"], capture_output=True, text=True)
        texte = sortie.stdout + sortie.stderr
        noeuds = int(texte.split("Nodes searched")[1].split(":")[1].split()[0])
        vitesse = int(texte.split("Nodes/second")[1].split(":")[1].split()[0])
        return vitesse, noeuds
    p = subprocess.Popen(["taskset", "-c", coeur, binaire], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
    p.stdin.write(f"setoption name Hash value {hash_}\nisready\n"); p.stdin.flush()
    while p.stdout.readline().strip() != "readyok":
        pass
    noeuds = temps = 0
    for fen in FENS:
        p.stdin.write(f"ucinewgame\nposition fen {fen}\ngo depth {prof}\n"); p.stdin.flush()
        derniere = ""
        while True:
            l = p.stdout.readline()
            if not l or l.startswith("bestmove"):
                break
            if " nodes " in l and " time " in l:
                derniere = l
        t = derniere.split()
        noeuds += int(t[t.index("nodes") + 1]); temps += int(t[t.index("time") + 1])
    p.stdin.write("quit\n"); p.stdin.flush(); p.wait()
    return noeuds * 1000 // max(temps, 1), noeuds

va, vb = [], []
for i in range(n):
    v, na = mesure(a); va.append(v)
    v, nb = mesure(b); vb.append(v)
    print(f"\r{i + 1}/{n}", end="", file=sys.stderr, flush=True)
print(file=sys.stderr)
if na != nb:
    print(f"ATTENTION : nœuds différents (A {na}, B {nb}) : les recherches diffèrent.")
ma, mb = statistics.median(va), statistics.median(vb)
f = lambda x: f"{x:,.0f}".replace(",", " ")
print(f"A : médiane {f(ma)} n/s, max {f(max(va))} ; B : médiane {f(mb)} n/s, max {f(max(vb))}")
print(f"B / A : {100 * (mb / ma - 1):+.1f} % (médianes), {100 * (max(vb) / max(va) - 1):+.1f} % (maximums)")
PY
