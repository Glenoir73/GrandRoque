#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""
erreur_stockfish.py - Erreur de l'évaluation STATIQUE de Stockfish (son réseau, sans recherche)
sur un fichier de validation, mesurée comme valider.sh : écart au carré entre la prédiction
σ(éval / k) et la cible 0,8 × σ(note / 154) + 0,2 × résultat (notes et résultats vus des Blancs).

    python3 erreur_stockfish.py validation_mixte.txt --stockfish /usr/games/stockfish -n 20000

Plusieurs Stockfish tournent en parallèle (--fils, défaut cœurs − 2) : la commande « eval »
réévalue la position une fois par pièce pour afficher son tableau, elle est lente.
Stockfish n'est pas entraîné à notre échelle : on essaie plusieurs k et on garde le meilleur
(ce qui l'avantage un peu). Le fichier étant mélangé, ses N premières lignes sont un échantillon.
Comparer au chiffre de valider.sh de nos réseaux sur le MÊME échantillon : --nos-reseaux lance
aussi valider sur ces N lignes. Biais à garder en tête : la moitié du jeu est notée par
Stockfish (avantage pour lui), et son réseau a été entraîné en partie sur des données Leela
proches de l'autre moitié.
"""
import argparse
import math
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor


def sig(x):
    return 1.0 / (1.0 + math.exp(-x))


def evaluer(stockfish, lignes, poids, echelle, num):
    """Évalue une tranche de positions avec un Stockfish à part ; renvoie [(éval, cible)]."""
    p = subprocess.Popen([os.path.expanduser(stockfish)], stdin=subprocess.PIPE,
                         stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, bufsize=1)
    p.stdin.write("uci\nisready\n")
    p.stdin.flush()
    while p.stdout.readline().strip() != "readyok":
        pass
    donnees = []
    for i, (fen, note, res) in enumerate(lignes):
        p.stdin.write(f"position fen {fen}\neval\n")
        p.stdin.flush()
        ev = None
        while True:
            l = p.stdout.readline()
            if not l:
                raise RuntimeError("Stockfish s'est arrêté")
            if l.startswith("Final evaluation"):
                t = l.split()
                try:
                    ev = float(t[2]) * 100       # pions → centipions (normalisés), vu des Blancs
                except ValueError:
                    ev = None                    # « none (in check) »
                break
        if ev is not None:
            donnees.append((ev, (1 - poids) * sig(note / echelle) + poids * res))
        if num == 0 and (i + 1) % 5000 == 0:
            print(f"  tranche 0 : {i + 1}/{len(lignes)} positions…", file=sys.stderr, flush=True)
    p.stdin.write("quit\n")
    p.stdin.flush()
    return donnees


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[1])
    ap.add_argument("validation")
    ap.add_argument("--stockfish", default="stockfish")
    ap.add_argument("-n", type=int, default=20000)
    ap.add_argument("--echelle", type=float, default=154)
    ap.add_argument("--poids", type=float, default=0.2)
    ap.add_argument("--fils", type=int, default=max(1, (os.cpu_count() or 2) - 2),
                    help="Stockfish lancés en parallèle (défaut : cœurs − 2)")
    ap.add_argument("--nos-reseaux", metavar="NOM", help="lance aussi valider.sh NOM sur le même échantillon")
    a = ap.parse_args()

    lignes = []
    with open(a.validation) as f:
        for l in f:
            t = l.split("|")
            if len(t) >= 3:
                lignes.append((t[0].strip(), int(t[1]), float(t[2])))
            if len(lignes) >= a.n:
                break

    f = max(1, min(a.fils, len(lignes)))
    tranches = [lignes[k::f] for k in range(f)]
    with ThreadPoolExecutor(f) as ex:
        res = ex.map(lambda kt: evaluer(a.stockfish, kt[1], a.poids, a.echelle, kt[0]), enumerate(tranches))
        donnees = [d for r in res for d in r]

    def erreur(k):
        return sum((sig(ev / k) - c) ** 2 for ev, c in donnees) / len(donnees) * 1000

    ref = sum((0.5 - c) ** 2 for _, c in donnees) / len(donnees) * 1000
    meilleur = min(range(60, 401, 5), key=erreur)
    print(f"{len(donnees)} positions ({len(lignes) - len(donnees)} sans évaluation)")
    print(f"(toujours 0,5)                      {ref:8.4f}")
    print(f"Stockfish statique, k = {a.echelle:.0f}         {erreur(a.echelle):8.4f}")
    print(f"Stockfish statique, k = {meilleur} (meilleur) {erreur(meilleur):8.4f}")

    if a.nos_reseaux:
        ech = "/tmp/erreur_stockfish_echantillon.txt"
        with open(a.validation) as f, open(ech, "w") as g:
            for i, l in enumerate(f):
                if i >= a.n:
                    break
                g.write(l)
        ici = os.path.dirname(os.path.abspath(__file__))
        subprocess.run([os.path.join(ici, "valider.sh"), ech, a.nos_reseaux,
                        str(a.echelle), str(a.poids)])


if __name__ == "__main__":
    main()
