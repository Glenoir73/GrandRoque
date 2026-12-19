#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""diag_notes.py - Compare, position par position, les notes d'un jeu de données à celles de notre
moteur (recherche à profondeur 1, réseau intégré ou EvalFile). Sert à comprendre pourquoi un jeu
a une forte erreur de validation : échelle différente (pente ≠ 1), notes bruitées (corrélation
faible), désaccords de signe, ou seulement certains seaux de matériel touchés.

    python3 diag_notes.py ech_leela79.txt ech_leela.txt ech_nous.txt -n 2000 --moteur ~/echecs-uci

Correction d'échelle : avec --courbe, écrit pour le PREMIER fichier la courbe qui ramène, seau par
seau, sa pente note/moteur à celle du fichier --cible (par défaut le dernier fichier donné) ;
à appliquer au .data correspondant avec « binpack harmoniser-bullet ».

    python3 diag_notes.py ech_leela79.txt ech_nous.txt -n 20000 --courbe correction79.txt

Entrée : fichiers au format « FEN | note | résultat » (note du point de vue des Blancs), comme
ceux de lire_bullet.py --texte ou de gen_donnees.py.
"""
import argparse
import math
import os
import subprocess


class Moteur:
    def __init__(self, chemin):
        self.p = subprocess.Popen([chemin], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.DEVNULL, text=True, bufsize=1)
        self.dire("uci"); self.attendre("uciok")
        self.dire("isready"); self.attendre("readyok")

    def dire(self, s):
        self.p.stdin.write(s + "\n"); self.p.stdin.flush()

    def attendre(self, mot):
        while True:
            l = self.p.stdout.readline()
            if not l or l.startswith(mot):
                return l

    def note(self, fen):
        self.dire(f"position fen {fen}"); self.dire("go depth 1")
        s = None
        while True:
            l = self.p.stdout.readline()
            if not l:
                return None
            if " score cp " in l:
                s = int(l.split(" score cp ")[1].split()[0])
            elif " score mate " in l:
                s = None
            if l.startswith("bestmove"):
                break
        if s is None:
            return None
        return s if fen.split()[1] == "w" else -s      # point de vue des Blancs

    def fermer(self):
        self.dire("quit")


def analyser(chemin, moteur, n):
    lignes = [l.strip().split(" | ") for l in open(chemin, encoding="utf-8")]
    lignes = [l for l in lignes if len(l) == 3]
    pas = max(1, len(lignes) // n)
    par_seau = {}
    for l in lignes[::pas][:n]:
        e = moteur.note(l[0])
        if e is None:
            continue
        pieces = sum(1 for c in l[0].split()[0] if c.isalpha())
        b = min(7, max(0, (pieces - 2) // 4))
        par_seau.setdefault(b, []).append((e, int(l[1]), float(l[2])))
    tous = [x for v in par_seau.values() for x in v]

    def stats(xs):
        e = [a for a, _, _ in xs]; s = [b for _, b, _ in xs]
        pente = sum(a * b for a, b in zip(e, s)) / max(1, sum(a * a for a in e))
        me, ms = sum(e) / len(e), sum(s) / len(s)
        cov = sum((a - me) * (b - ms) for a, b in zip(e, s))
        ve = sum((a - me) ** 2 for a in e); vs = sum((b - ms) ** 2 for b in s)
        corr = cov / math.sqrt(ve * vs) if ve and vs else float("nan")
        signe = sum(1 for a, b in zip(e, s) if abs(a) > 100 and abs(b) > 100 and (a > 0) != (b > 0)) / len(xs)
        med_e = sorted(abs(a) for a in e)[len(e) // 2]; med_s = sorted(abs(b) for b in s)[len(s) // 2]
        return pente, corr, signe, med_e, med_s

    pentes = {}
    for b in [None] + sorted(par_seau):
        xs = tous if b is None else par_seau[b]
        if len(xs) >= 100:
            pentes[b] = stats(xs)[0]
    print(f"\n== {os.path.basename(chemin)} ({len(tous)} positions)")
    print("seau    pos.   pente note/moteur   corrélation   signes opposés   |moteur| méd.   |note| méd.")
    for b in [None] + sorted(par_seau):
        xs = tous if b is None else par_seau[b]
        if len(xs) < 30:
            continue
        p, c, sg, me, ms = stats(xs)
        nom = "tous" if b is None else f"{b:>4}"
        print(f"{nom}  {len(xs):>6}   {p:>8.2f}            {c:>6.2f}        {100 * sg:>5.1f} %        {me:>6}         {ms:>6}")
    return pentes


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("fichiers", nargs="+")
    ap.add_argument("-n", type=int, default=2000)
    ap.add_argument("--moteur", default=os.path.expanduser("~/echecs-uci"))
    ap.add_argument("--courbe", help="écrit la correction d'échelle du premier fichier vers la cible")
    ap.add_argument("--cible", help="fichier de référence (défaut : le dernier)")
    a = ap.parse_args()
    m = Moteur(a.moteur)
    resultats = {}
    try:
        for f in a.fichiers:
            resultats[f] = analyser(f, m, a.n)
        if a.cible and a.cible not in resultats:
            resultats[a.cible] = analyser(a.cible, m, a.n)
    finally:
        m.fermer()
    if a.courbe:
        src = resultats[a.fichiers[0]]
        cib = resultats[a.cible or a.fichiers[-1]]
        print(f"\nCorrection de {a.fichiers[0]} vers {a.cible or a.fichiers[-1]} (note × facteur) :")
        with open(a.courbe, "w") as f:
            f.write("# seau note note_corrigee (diag_notes.py : pente ramenée à celle de la cible)\n")
            for b in range(8):
                ps, pc = src.get(b, src[None]), cib.get(b, cib[None])
                k = pc / ps
                print(f"  seau {b} : × {k:.3f}")
                f.write(f"{b} -10000 {-10000 * k:.1f}\n{b} 10000 {10000 * k:.1f}\n")
        print(f"Courbe écrite dans {a.courbe}")


if __name__ == "__main__":
    main()
