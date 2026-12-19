#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""
calibrer_leela.py - Harmonise les notes des données de Leela sur celles de Stockfish.

PRINCIPE
    Les notes des binpacks de Leela ne sont pas à l'échelle de nos données (Stockfish à 5 000
    nœuds) : Leela note les gros avantages beaucoup plus prudemment (voir nnue/README.md, essai
    l256). On fait noter un échantillon de positions de Leela par Stockfish, avec le même réglage
    que gen_donnees.py, puis on mesure, pour chaque phase de partie (8 seaux de matériel, comme les
    seaux de sortie du réseau), la note moyenne de Stockfish en fonction de celle de Leela. La
    courbe obtenue (croissante, non linéaire) sert ensuite à convertir gratuitement tout le
    binpack : binpack harmoniser (voir nnue/README.md).

UTILISATION
    B=~/echecs_suite/nnue/entrainement/target/release/binpack
    $B texte ~/leela/test80-2024-06-jun-2tb7p.min-v2.v6.binpack 300000 500 > echantillon_leela.txt
    python3 calibrer_leela.py echantillon_leela.txt --stockfish ~/stockfish --sortie courbe_leela.txt

    --processus N : processus Stockfish (défaut : cœurs − 1 ; réduire si la génération tourne)
    --noeuds 5000 : comme gen_donnees.py

SORTIE
    courbe_leela.txt : lignes « seau note_leela note_stockfish », points croissants par seau,
    à interpolation linéaire ; au-delà des points extrêmes, pente 1 (décalage constant).
    Un tableau de contrôle est affiché (notes de Stockfish pour quelques notes de Leela).
"""
import argparse
import math
import multiprocessing as mp
import os
import sys
from bisect import bisect_left

import chess

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gen_donnees import MAT, Stockfish  # noqa: E402

SEAUX = 8
BORNE = 3000          # notes écrêtées à ±BORNE pour l'ajustement
PAR_POINT = 1500      # positions par point de la courbe
MIN_SEAU = 6000       # en dessous, le seau prend la courbe globale


def seau(fen):
    pieces = sum(1 for ch in fen.split(" ")[0] if ch.isalpha())
    return min(SEAUX - 1, max(0, (pieces - 2) // 4))


def noter(args):
    lignes, chemin_sf, noeuds = args
    sf = Stockfish(chemin_sf)
    res = []
    try:
        for fen, leela, resultat in lignes:
            sf.nouvelle_partie()
            coup, s = sf.chercher(fen, noeuds)
            b = chess.Board(fen)
            try:
                m = chess.Move.from_uci(coup)
            except ValueError:
                continue
            # Même filtre que gen_donnees.py : meilleur coup calme. Les mats ne sont PAS écartés :
            # ils sont comptés à ±BORNE. Les écarter retirait justement les positions où Leela
            # voit un gros avantage et Stockfish aussi, et faussait la courbe vers le bas.
            if abs(s) < MAT and (m not in b.legal_moves or b.is_capture(m) or m.promotion is not None):
                continue
            s = max(-BORNE, min(BORNE, s))
            blancs = s if b.turn == chess.WHITE else -s
            res.append((seau(fen), leela, blancs, resultat))
    finally:
        sf.fermer()
    return res


def isotone(xs, ys, poids):
    """Régression croissante (pool adjacent violators)."""
    blocs = []   # [somme poids·y, somme poids, somme poids·x]
    for x, y, w in zip(xs, ys, poids):
        blocs.append([y * w, w, x * w])
        while len(blocs) > 1 and blocs[-2][0] / blocs[-2][1] > blocs[-1][0] / blocs[-1][1]:
            a = blocs.pop()
            blocs[-1] = [blocs[-1][0] + a[0], blocs[-1][1] + a[1], blocs[-1][2] + a[2]]
    return [(b[2] / b[1], b[0] / b[1]) for b in blocs]


def courbe(paires):
    paires = sorted((max(-BORNE, min(BORNE, l)), max(-BORNE, min(BORNE, s))) for l, s in paires)
    xs, ys, ws = [], [], []
    for i in range(0, len(paires), PAR_POINT):
        g = paires[i:i + PAR_POINT]
        if len(g) < PAR_POINT // 3 and xs:
            break
        xs.append(sum(p[0] for p in g) / len(g))
        ys.append(sum(p[1] for p in g) / len(g))
        ws.append(len(g))
    pts = isotone(xs, ys, ws)
    # points distincts en x
    propres = []
    for x, y in pts:
        if propres and x <= propres[-1][0] + 1e-9:
            continue
        propres.append((x, y))
    return propres


def quantiles(paires):
    """Correspondance par quantiles : la note de Leela qui a q % de positions en dessous d'elle
    correspond à la note de Stockfish qui a aussi q % de positions en dessous. Contrairement à la
    moyenne conditionnelle, elle n'écrase pas les extrêmes (« régression vers la moyenne » : quand
    on trie par la note de Leela, ses erreurs se concentrent aux extrêmes et la moyenne de
    Stockfish y paraît plus petite qu'elle n'est)."""
    ls = sorted(max(-BORNE, min(BORNE, l)) for l, _ in paires)
    ss = sorted(s for _, s in paires)
    n = len(ls)
    # quantiles plus serrés aux extrémités (où sont les gros avantages)
    qs = sorted(set([0.001, 0.0025, 0.005, 0.01, 0.02, 0.03] + [k / 100 for k in range(4, 97)]
                    + [0.97, 0.98, 0.99, 0.995, 0.9975, 0.999]))
    pts = []
    for q in qs:
        i = min(n - 1, int(q * n))
        x, y = ls[i], ss[i]
        if pts and x <= pts[-1][0]:
            continue
        pts.append((float(x), float(max(y, pts[-1][1] if pts else y))))
    return pts


def appliquer(pts, x):
    if len(pts) == 1:
        return pts[0][1]
    # Hors des points mesurés (gros avantages, rares) : pente 1, pas d'extrapolation hasardeuse
    if x <= pts[0][0]:
        return pts[0][1] + (x - pts[0][0])
    if x >= pts[-1][0]:
        return pts[-1][1] + (x - pts[-1][0])
    xs = [p[0] for p in pts]
    i = bisect_left(xs, x)
    i = min(max(i, 1), len(pts) - 1)
    (x0, y0), (x1, y1) = pts[i - 1], pts[i]
    return y0 + (y1 - y0) * (x - x0) / (x1 - x0)


def perte(notes, resultats, k):
    """Entropie croisée moyenne entre σ(note / k) et le résultat (0, ½, 1) : plus bas = meilleure
    prédiction du résultat de la partie."""
    t = 0.0
    for x, r in zip(notes, resultats):
        p = 1 / (1 + math.exp(-max(-50, min(50, x / k))))
        p = min(1 - 1e-6, max(1e-6, p))
        t -= r * math.log(p) + (1 - r) * math.log(1 - p)
    return t / len(notes)


def meilleure_echelle(notes, resultats):
    """Échelle k qui fait le mieux prédire le résultat par σ(note / k) (recherche par sections d'or)."""
    a, b = 30.0, 20000.0
    g = (5 ** 0.5 - 1) / 2
    for _ in range(40):
        c, d = b - g * (b - a), a + g * (b - a)
        if perte(notes, resultats, c) < perte(notes, resultats, d):
            b = d
        else:
            a = c
    k = (a + b) / 2
    return k, perte(notes, resultats, k)


def comparer_au_resultat(res):
    """Qui prédit le mieux le résultat de la partie : la note de Leela ou celle de Stockfish ?
    Chaque note reçoit sa propre meilleure échelle (comparaison équitable). Biais à connaître : ce
    sont des parties de Leela, que sa propre évaluation a guidées."""
    print("\nPrédiction du résultat de la partie (entropie croisée, plus bas = mieux ; k = meilleure échelle) :")
    print("seau  positions   aucune note    Leela (k)          Stockfish (k)      rapport k Stockfish/Leela")
    lignes = [(None, res)] + [(b, [r for r in res if r[0] == b]) for b in range(SEAUX)]
    rapports = {}
    for b, rr in lignes:
        if len(rr) < (200 if b is None else MIN_SEAU):
            continue
        resultats = [r[3] / 2 for r in rr]
        m = sum(resultats) / len(resultats)
        base = -sum(r * math.log(m) + (1 - r) * math.log(1 - m) for r in resultats) / len(resultats)
        kl, pl = meilleure_echelle([r[1] for r in rr], resultats)
        if all(r[2] == 0 for r in rr):          # --sans-stockfish : pas de notes de Stockfish
            ks, ps = kl, float("nan")
        else:
            ks, ps = meilleure_echelle([r[2] for r in rr], resultats)
        rapports[b] = (ks / kl, kl)
        nom = "tous" if b is None else f"{b:>4}"
        print(f"{nom}  {len(rr):>9}   {base:.4f}        {pl:.4f} ({kl:4.0f})     {ps:.4f} ({ks:4.0f})     {ks / kl:.2f}")
    return rapports


def noter_echantillon(a):
    lignes = []
    for l in open(a.echantillon, encoding="utf-8"):
        p = l.strip().split(" | ")
        if len(p) == 3:
            lignes.append((p[0], int(p[1]), int(round(float(p[2]) * 2))))   # résultat Blancs ×2 : 0, 1, 2
    if not lignes:
        sys.exit("échantillon vide")
    print(f"{len(lignes)} positions à faire noter par Stockfish ({a.noeuds} nœuds, {a.processus} processus)…", flush=True)
    paquets = [(lignes[i:i + 500], a.stockfish, a.noeuds) for i in range(0, len(lignes), 500)]
    res = []
    with mp.Pool(a.processus) as pool:
        for k, r in enumerate(pool.imap_unordered(noter, paquets), 1):
            res.extend(r)
            if k % 20 == 0:
                print(f"  {len(res)} positions notées", flush=True)
    print(f"{len(res)} positions gardées (meilleur coup calme ou mat)")
    return res


def main():
    global PAR_POINT, MIN_SEAU
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("echantillon", help="sortie de « binpack texte » (FEN | note | résultat)")
    ap.add_argument("--stockfish", default=None,
                    help="Stockfish pour noter l'échantillon (inutile avec --sans-stockfish)")
    ap.add_argument("--sans-stockfish", action="store_true",
                    help="méthode resultat seule : l'échelle de Leela se mesure sur le résultat des parties, "
                         "sans faire noter l'échantillon (quelques secondes au lieu d'une heure)")
    ap.add_argument("--noeuds", type=int, default=5000)
    ap.add_argument("--processus", type=int, default=max(1, (os.cpu_count() or 2) - 1))
    ap.add_argument("--sortie", default="courbe_leela.txt")
    ap.add_argument("--methode", choices=("quantiles", "moyenne", "resultat"), default="quantiles",
                    help="quantiles (défaut), moyenne conditionnelle, ou resultat (échelle qui prédit "
                         "le mieux le résultat des parties, rapportée à celle de Stockfish)")
    ap.add_argument("--echelle", type=float, default=0,
                    help="méthode resultat : échelle de l'entraînement (154) ; la note harmonisée est alors "
                         "note × echelle / k_Leela du seau, pour que σ(note harmonisée / echelle) donne "
                         "l'espérance de gain mesurée sur les parties de Leela")
    ap.add_argument("--paires", default="paires_leela.txt",
                    help="notes (seau, Leela, Stockfish) enregistrées ; si le fichier existe, il est relu "
                         "au lieu de refaire noter l'échantillon")
    ap.add_argument("--par-point", type=int, default=PAR_POINT, help="positions par point (méthode moyenne)")
    ap.add_argument("--min-seau", type=int, default=MIN_SEAU, help="positions minimales pour une courbe propre au seau")
    a = ap.parse_args()
    PAR_POINT, MIN_SEAU = a.par_point, a.min_seau

    if a.sans_stockfish:
        if a.methode != "resultat" or not a.echelle:
            sys.exit("--sans-stockfish : utiliser --methode resultat --echelle 154")
        res = []
        for l in open(a.echantillon, encoding="utf-8"):
            p = l.strip().split(" | ")
            if len(p) == 3:
                res.append((seau(p[0]), int(p[1]), 0, int(round(float(p[2]) * 2))))
        print(f"{len(res)} positions (notes de Leela et résultats seulement)")
    elif os.path.exists(a.paires):
        res = [tuple(int(v) for v in l.split()) for l in open(a.paires) if l.strip()]
        if res and len(res[0]) < 4:
            sys.exit(f"{a.paires} vient d'une ancienne version (sans le résultat des parties) : le supprimer et relancer")
        print(f"{len(res)} notes relues dans {a.paires} (le supprimer pour refaire noter l'échantillon)")
    else:
        if not a.stockfish:
            sys.exit("--stockfish requis (ou --sans-stockfish avec --methode resultat)")
        res = noter_echantillon(a)
        with open(a.paires, "w") as f:
            for r in res:
                f.write(f"{r[0]} {r[1]} {r[2]} {r[3]}\n")
    rapports = comparer_au_resultat(res)
    # Méthode « resultat » : note de Leela ramenée à l'échelle de Stockfish par le rapport des
    # échelles qui prédisent le mieux le résultat (même espérance de gain pour la même note).
    ajuster = quantiles if a.methode == "quantiles" else courbe

    courbes = {}
    if a.methode == "resultat":
        for b in range(SEAUX):
            ks_kl, kl = rapports.get(b, rapports.get(None, (1.0, 1.0)))
            k = a.echelle / kl if a.echelle else ks_kl
            courbes[b] = [(-BORNE, -BORNE * k), (BORNE, BORNE * k)]
            print(f"  seau {b} : note harmonisée = note de Leela × {k:.2f}")
    else:
        globale = ajuster([(l, s) for _, l, s, _r in res])
        for b in range(SEAUX):
            p = [(l, s) for sb, l, s, _r in res if sb == b]
            courbes[b] = ajuster(p) if len(p) >= MIN_SEAU else globale
            print(f"  seau {b} ({2 + 4 * b}–{5 + 4 * b} pièces) : {len(p)} positions{'' if len(p) >= MIN_SEAU else ' → courbe globale'}")

    with open(a.sortie, "w") as f:
        f.write(f"# seau note_leela note_stockfish (calibrer_leela.py, méthode {a.methode})\n")
        for b in range(SEAUX):
            for x, y in courbes[b]:
                f.write(f"{b} {x:.1f} {y:.1f}\n")

    # Contrôle
    def ecart(conv):
        e = [(max(-BORNE, min(BORNE, conv(b, l))) - s) ** 2 for b, l, s, _r in res]
        return (sum(e) / len(e)) ** 0.5
    print(f"\nÉcart quadratique moyen avec Stockfish : {ecart(lambda b, l: l):.0f} (notes brutes de Leela) "
          f"→ {ecart(lambda b, l: appliquer(courbes[b], l)):.0f} (harmonisées, méthode {a.methode})")
    print("\nNote de Stockfish pour une note de Leela, par seau :")
    points = [50, 100, 200, 400, 800, 1500]
    print("seau  " + "".join(f"{p:>8}" for p in points))
    for b in range(SEAUX):
        print(f"{b:>4}  " + "".join(f"{appliquer(courbes[b], p):>8.0f}" for p in points))
    print(f"\nCourbe écrite dans {a.sortie}")


if __name__ == "__main__":
    main()
