#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""resoudre.py - Combien de positions critiques le moteur résout-il, et dans quelles conditions ?

Fait chercher le moteur sur chaque position d'un fichier EPD (« bm » : le ou les bons coups,
« id » : description, comme positions_critiques.epd d'analyser_defaites.py) et compte celles où
il joue un bon coup. Plusieurs configurations et plusieurs limites se comparent en une fois :

  # Profondeur ou élagage ? Le taux de réussite monte-t-il avec le temps ?
  resoudre.py analyse_defaites/positions_critiques.epd --temps 0.3,3,30

  # À profondeur égale, quel élagage cache les bons coups ?
  resoudre.py positions.epd --profondeur 14 --configs \\
      "normal=;sans_rfp=Desactiver=2;sans_nul=Desactiver=32768;sans_lmr=Desactiver=16384;sans_qs=Desactiver=73728"

Chaque configuration : nom=options UCI séparées par des virgules (« Desactiver=32768,Hash=128 »).
Options : --moteur (~/echecs-uci), --fils (cœurs − 2), --sortie (resolution.csv).
Le moteur joue sur un seul fil, avec une table de transposition vidée à chaque position.
"""
import argparse
import csv
import multiprocessing as mp
import os
import re
import sys
from collections import defaultdict

import chess
import chess.engine

_moteur = None


def _init(chemin):
    global _moteur
    _moteur = chess.engine.SimpleEngine.popen_uci(chemin)


def lire_epd(chemin):
    positions = []
    with open(chemin, encoding="utf-8") as f:
        for ligne in f:
            ligne = ligne.strip()
            if not ligne:
                continue
            b, ops = chess.Board.from_epd(ligne)
            bons = ops.get("bm") or []
            if not bons:
                continue
            ident = ops.get("id", "")
            # Catégories éventuelles d'analyser_defaites.py, à la fin de l'id : « … tactique+jugement »
            cats = ident.split()[-1] if ident else ""
            positions.append({"fen": b.fen(), "bm": [m.uci() for m in bons], "id": ident, "cats": cats})
    return positions


def _resoudre(tache):
    i, fen, options, limite = tache
    _moteur.configure({"Threads": 1, "Hash": 64, **options})
    b = chess.Board(fen)
    lim = chess.engine.Limit(time=limite[1]) if limite[0] == "temps" else chess.engine.Limit(depth=limite[1])
    # game=object() : nouvelle partie pour le moteur (ucinewgame), table vidée
    r = _moteur.play(b, lim, game=object(), info=chess.engine.INFO_BASIC)
    prof = r.info.get("depth") if r.info else None
    return i, r.move.uci() if r.move else None, prof


def parse_configs(texte):
    configs = []
    for bloc in [c for c in texte.split(";") if c.strip()]:
        nom, _, opts = bloc.partition("=")
        options = {}
        for o in [x for x in opts.split(",") if x.strip()]:
            k, _, v = o.partition("=")
            options[k.strip()] = int(v) if v.strip().lstrip("-").isdigit() else v.strip()
        configs.append((nom.strip(), options))
    return configs


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("epd")
    ap.add_argument("--moteur", default=os.path.expanduser("~/echecs-uci"))
    ap.add_argument("--temps", help="temps par position, en secondes, séparés par des virgules")
    ap.add_argument("--profondeur", help="profondeurs fixes, séparées par des virgules")
    ap.add_argument("--configs", default="normal=", help="nom=options;nom=options…")
    ap.add_argument("--fils", type=int, default=max(1, (os.cpu_count() or 4) - 2))
    ap.add_argument("--sortie", default="resolution.csv")
    a = ap.parse_args()

    positions = lire_epd(a.epd)
    if not positions:
        sys.exit("aucune position avec « bm » dans " + a.epd)
    limites = []
    if a.temps:
        limites += [("temps", float(x)) for x in a.temps.split(",")]
    if a.profondeur:
        limites += [("prof", int(x)) for x in a.profondeur.split(",")]
    if not limites:
        limites = [("temps", 1.0)]
    configs = parse_configs(a.configs)
    nom_lim = lambda l: (f"{l[1]:g} s" if l[0] == "temps" else f"prof {l[1]}")
    cout = sum(l[1] for l in limites if l[0] == "temps") * len(positions) * len(configs) / a.fils
    print(f"{len(positions)} positions × {len(configs)} configuration(s) × {len(limites)} limite(s), {a.fils} processus"
          + (f", ≈ {cout / 60:.0f} min pour les limites de temps" if cout else ""))

    resultats = {}       # (config, limite) -> {indice: (coup, profondeur)}
    with mp.Pool(a.fils, initializer=_init, initargs=(a.moteur,)) as pool:
        for nom, opts in configs:
            for lim in limites:
                taches = [(i, p["fen"], opts, lim) for i, p in enumerate(positions)]
                res = {}
                for i, coup, prof in pool.imap_unordered(_resoudre, taches):
                    res[i] = (coup, prof)
                resultats[(nom, nom_lim(lim))] = res
                ok = sum(1 for i, (c, _) in res.items() if c in positions[i]["bm"])
                profs = [p for _, p in res.values() if p]
                pm = f", profondeur moyenne {sum(profs) / len(profs):.1f}" if profs else ""
                print(f"  {nom:<14} {nom_lim(lim):<9} {ok:>4}/{len(positions)}  {100 * ok / len(positions):5.1f} %{pm}", flush=True)

    # Par catégorie (si les id en portent)
    cats = sorted({c for p in positions for c in p["cats"].split("+") if c})
    if cats and all(re.fullmatch(r"[a-z]+", c) for c in cats):
        print("\nRéussite par catégorie (positions d'analyser_defaites.py) :")
        entete = "  " + " " * 24 + "".join(f"{c[:11]:>12}" for c in cats)
        print(entete)
        for cle, res in resultats.items():
            ligne = f"  {cle[0][:12]:<12} {cle[1]:<11}"
            for c in cats:
                ids = [i for i, p in enumerate(positions) if c in p["cats"].split("+")]
                ok = sum(1 for i in ids if res[i][0] in positions[i]["bm"])
                ligne += f"{f'{ok}/{len(ids)}':>12}"
            print(ligne)

    # Positions résolues par certaines configurations seulement
    if len(resultats) > 1:
        cles = list(resultats)
        print("\nPositions résolues par certaines configurations seulement :")
        n = 0
        for i, p in enumerate(positions):
            oui = [f"{k[0]} {k[1]}" for k in cles if resultats[k][i][0] in p["bm"]]
            if 0 < len(oui) < len(cles):
                n += 1
                if n <= 15:
                    print(f"  {p['id'] or p['fen']} : {', '.join(oui)}")
        if n > 15:
            print(f"  … et {n - 15} autres (voir {a.sortie})")

    with open(a.sortie, "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        cles = list(resultats)
        w.writerow(["id", "fen", "bons_coups"] + [f"{k[0]} {k[1]}" for k in cles])
        for i, p in enumerate(positions):
            w.writerow([p["id"], p["fen"], " ".join(p["bm"])]
                       + [f"{resultats[k][i][0]}{'*' if resultats[k][i][0] in p['bm'] else ''}" for k in cles])
    print(f"\nDétail : {a.sortie} (« * » : bon coup)")


if __name__ == "__main__":
    main()
