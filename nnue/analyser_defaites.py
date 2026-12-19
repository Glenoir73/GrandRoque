#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""analyser_defaites.py - Trouve et classe le coup fautif de chaque défaite d'un match.

Lit le PGN d'un match fastchess, fait analyser par Stockfish à pleine force chaque position des
parties perdues (et, avec --nulles, des nulles où le moteur était gagnant), repère dans chacune
l'erreur décisive du moteur et la classe :

  phase       ouverture / milieu / finale (et « table » : 7 pièces ou moins, couvert par les
              tables de finales Syzygy)
  tactique    le meilleur coup de l'arbitre est une prise, un échec ou une promotion, ou notre
              coup laisse une telle réponse gagnante : la recherche n'a pas vu assez loin
  jugement    notre moteur se croyait bien (sa propre évaluation, notée dans le PGN, dépasse
              nettement celle de l'arbitre) : erreur d'évaluation ou d'horizon
  temps       le coup a été joué avec peu de réflexion (temps ou profondeur nettement sous la
              médiane de la partie)

Utilisation (dans l'environnement virtuel qui a python-chess) :
    ~/venv-echecs/bin/python analyser_defaites.py match_sf3000_v7.pgn --stockfish $(which stockfish)

Options : --moteur echecs (nom du moteur dans le PGN), --profondeur 16, --fils (cœurs − 2),
--seuil 0.20 (perte d'espérance de gain qui fait une erreur), --nulles, --sortie analyse_defaites.

Produit dans le dossier de sortie :
    rapport.txt                 bilan par catégorie et par phase, avec les parties gâchées
    erreurs.csv                 une ligne par défaite : position, coups, évaluations, catégories
    positions_critiques.epd     les positions fautives avec le bon coup (« bm ») : jeu de test
"""
import argparse
import csv
import math
import multiprocessing as mp
import os
import re
import statistics
import sys
from collections import Counter

import chess
import chess.engine
import chess.pgn

MAT = 10000
# Commentaire fastchess : « {+0.58/11 0.208s} », « {+M5/5 0.017s} », « {-M2/245 0.002s, ...} »
MOTIF = re.compile(r"([+-]?)(M?)(\d+(?:\.\d+)?)/(\d+)\s+(\d+(?:\.\d+)?)s")


def lire_commentaire(c):
    """(évaluation en centipions pour le camp qui a joué, profondeur, temps en s) ou None."""
    m = MOTIF.search(c or "")
    if not m:
        return None
    signe = -1 if m.group(1) == "-" else 1
    if m.group(2) == "M":
        cp = signe * (MAT - int(float(m.group(3))))
    else:
        cp = int(round(signe * float(m.group(3)) * 100))
    return cp, int(m.group(4)), float(m.group(5))


def esperance(cp):
    """Espérance de gain (0 à 1) d'une évaluation en centipions, même convention que Stockfish
    (≈ 50 % de victoire pour 100 centipions d'avance) ; insensible aux écarts entre gros scores."""
    return 1.0 / (1.0 + math.exp(-cp / 160.0))


def score_cp(info_score, camp):
    s = info_score.pov(camp)
    return s.score(mate_score=MAT)


# ---- Analyse parallèle : un Stockfish par processus ----
_moteur = None


def _init(chemin, hash_mo):
    global _moteur
    _moteur = chess.engine.SimpleEngine.popen_uci(chemin)
    _moteur.configure({"Threads": 1, "Hash": hash_mo})


def _analyser_partie(args):
    """Analyse toutes les positions d'une partie : [(cp pour le camp au trait, meilleur coup uci)]."""
    ident, fens, profondeur = args
    res = []
    _moteur.configure({"Clear Hash": None}) if "Clear Hash" in _moteur.options else None
    for fen in fens:
        b = chess.Board(fen)
        if b.is_game_over():
            r = b.result(claim_draw=True)
            cp = 0 if r == "1/2-1/2" else -MAT        # le camp au trait est mat
            res.append((cp, None))
            continue
        info = _moteur.analyse(b, chess.engine.Limit(depth=profondeur))
        pv = info.get("pv") or []
        res.append((score_cp(info["score"], b.turn), pv[0].uci() if pv else None))
    return ident, res


def phase(b, ply_depuis_debut):
    pieces = len(b.piece_map())
    if pieces <= 7:
        return "table"
    lourdes = sum(1 for p in b.piece_map().values() if p.piece_type not in (chess.PAWN, chess.KING))
    if ply_depuis_debut < 16:
        return "ouverture"
    if lourdes <= 6:
        return "finale"
    return "milieu"


def coup_tactique(b, uci):
    if not uci:
        return False
    m = chess.Move.from_uci(uci)
    return b.is_capture(m) or b.gives_check(m) or m.promotion is not None


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("pgn")
    ap.add_argument("--stockfish", default="stockfish")
    ap.add_argument("--moteur", default="echecs", help="nom de notre moteur dans le PGN")
    ap.add_argument("--profondeur", type=int, default=16)
    ap.add_argument("--fils", type=int, default=max(1, (os.cpu_count() or 4) - 2))
    ap.add_argument("--seuil", type=float, default=0.20, help="perte d'espérance qui fait une erreur")
    ap.add_argument("--nulles", action="store_true", help="analyser aussi les nulles")
    ap.add_argument("--hash", type=int, default=64)
    ap.add_argument("--sortie", default="analyse_defaites")
    a = ap.parse_args()

    # 1. Parties à analyser
    parties = []
    with open(a.pgn, encoding="utf-8", errors="replace") as f:
        n = 0
        while True:
            g = chess.pgn.read_game(f)
            if g is None:
                break
            n += 1
            h = g.headers
            if h.get("White") == a.moteur:
                camp = chess.WHITE
            elif h.get("Black") == a.moteur:
                camp = chess.BLACK
            else:
                continue
            res = h.get("Result", "*")
            perdue = (res == "0-1" and camp == chess.WHITE) or (res == "1-0" and camp == chess.BLACK)
            if not (perdue or (a.nulles and res == "1/2-1/2")):
                continue
            b = g.board()
            fens, coups, notes = [b.fen()], [], []
            for nd in g.mainline():
                notes.append(lire_commentaire(nd.comment))
                coups.append(nd.move)
                b.push(nd.move)
                fens.append(b.fen())
            parties.append({"id": n, "camp": camp, "res": res, "perdue": perdue, "debut": g.board(),
                            "fens": fens, "coups": coups, "notes": notes,
                            "titre": f"{h.get('White')} - {h.get('Black')} {res}"})
    total = sum(len(p["fens"]) for p in parties)
    print(f"{len(parties)} parties à analyser ({total} positions), Stockfish profondeur {a.profondeur}, {a.fils} processus")
    if not parties:
        return

    # 2. Analyse par l'arbitre
    evals = {}
    taches = [(p["id"], p["fens"], a.profondeur) for p in parties]
    with mp.Pool(a.fils, initializer=_init, initargs=(a.stockfish, a.hash)) as pool:
        for i, (ident, res) in enumerate(pool.imap_unordered(_analyser_partie, taches), 1):
            evals[ident] = res
            if i % 10 == 0 or i == len(taches):
                print(f"  {i}/{len(taches)} parties analysées", flush=True)

    # 3. Erreur décisive de chaque partie
    os.makedirs(a.sortie, exist_ok=True)
    lignes, gachees = [], 0
    cat = Counter()
    par_phase = Counter()
    bascule = Counter()       # défaites progressives : phase où l'espérance passe durablement sous 25 %
    for p in parties:
        ev = evals[p["id"]]
        camp = p["camp"]
        b = p["debut"].copy()
        nos_coups = []            # (ply, espérance avant, après, cp avant, cp après)
        temps, profs = [], []
        max_esp = 0.0
        for ply, mv in enumerate(p["coups"]):
            if b.turn == camp:
                cp_av = ev[ply][0]                    # pour nous (nous avons le trait)
                cp_ap = -ev[ply + 1][0]               # après notre coup, l'adversaire a le trait
                e_av, e_ap = esperance(cp_av), esperance(cp_ap)
                max_esp = max(max_esp, e_av)
                nos_coups.append((ply, e_av, e_ap, cp_av, cp_ap))
                if p["notes"][ply]:
                    profs.append(p["notes"][ply][1])
                    temps.append(p["notes"][ply][2])
            b.push(mv)
        if not nos_coups:
            continue
        if max_esp >= 0.75:
            gachees += 1
        # Première perte d'au moins « seuil » depuis une position pas déjà perdue, sur un coup
        # différent de celui de l'arbitre. À défaut : défaite progressive, sans erreur nette (on
        # retient alors la plus grosse perte parmi nos coups qui ne sont pas celui de l'arbitre).
        def different(c):
            return ev[c[0]][1] is not None and ev[c[0]][1] != p["coups"][c[0]].uci()
        fautif = next((c for c in nos_coups if c[1] - c[2] >= a.seuil and c[1] >= 0.30 and different(c)), None)
        progressive = fautif is None
        if progressive:
            candidats = [c for c in nos_coups if different(c)] or nos_coups
            fautif = max(candidats, key=lambda c: c[1] - c[2])
        ply, e_av, e_ap, cp_av, cp_ap = fautif
        pos = chess.Board(p["fens"][ply])
        joue = p["coups"][ply].uci()
        meilleur = ev[ply][1]
        reponse = ev[ply + 1][1]
        note = p["notes"][ply]
        notre_eval = note[0] if note else None
        prof, t = (note[1], note[2]) if note else (None, None)

        categories = []
        ph = phase(pos, ply)
        if progressive:
            # Pas d'erreur nette : la partie a glissé coup après coup. Classée à part ; on note la
            # phase où elle a basculé (espérance passée durablement sous 25 %).
            cat["progressive"] += 1
            idx = next((i for i in range(len(nos_coups)) if all(c[2] < 0.25 for c in nos_coups[i:])), len(nos_coups) - 1)
            ply_b = nos_coups[idx][0]
            ph_b = phase(chess.Board(p["fens"][ply_b]), ply_b)
            bascule[ph_b] += 1
            ph = ph_b
            lignes.append({
                "partie": p["id"], "titre": p["titre"], "coup": ply // 2 + 1, "phase": ph,
                "categories": "progressive", "fen": p["fens"][ply], "joue": joue,
                "meilleur": meilleur or "", "reponse": reponse or "",
                "esperance_avant": f"{e_av:.2f}", "esperance_apres": f"{e_ap:.2f}",
                "arbitre_avant_cp": cp_av, "arbitre_apres_cp": cp_ap,
                "notre_eval_cp": "" if notre_eval is None else notre_eval,
                "notre_profondeur": "" if prof is None else prof, "notre_temps_s": "" if t is None else t,
                "gachee": "oui" if max_esp >= 0.75 else "",
            })
            continue
        par_phase[ph] += 1
        apres = chess.Board(p["fens"][ply + 1])
        if (coup_tactique(pos, meilleur) and meilleur != joue) or coup_tactique(apres, reponse):
            categories.append("tactique")
        if notre_eval is not None and notre_eval - cp_ap >= 150:
            categories.append("jugement")
        if temps and t is not None and (t < 0.5 * statistics.median(temps) or
                                        (profs and prof is not None and prof < statistics.median(profs) - 3)):
            categories.append("temps")
        if ph == "table":
            categories.append("table")
        if not categories:
            categories.append("positionnelle")
        for c in categories:
            cat[c] += 1
        lignes.append({
            "partie": p["id"], "titre": p["titre"], "coup": ply // 2 + 1, "phase": ph,
            "categories": "+".join(categories), "fen": p["fens"][ply], "joue": joue,
            "meilleur": meilleur or "", "reponse": reponse or "",
            "esperance_avant": f"{e_av:.2f}", "esperance_apres": f"{e_ap:.2f}",
            "arbitre_avant_cp": cp_av, "arbitre_apres_cp": cp_ap,
            "notre_eval_cp": "" if notre_eval is None else notre_eval,
            "notre_profondeur": "" if prof is None else prof, "notre_temps_s": "" if t is None else t,
            "gachee": "oui" if max_esp >= 0.75 else "",
        })

    # 4. Sorties
    with open(os.path.join(a.sortie, "erreurs.csv"), "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=list(lignes[0].keys()))
        w.writeheader()
        w.writerows(lignes)
    with open(os.path.join(a.sortie, "positions_critiques.epd"), "w", encoding="utf-8") as f:
        for l in lignes:
            if not l["meilleur"] or l["categories"] == "progressive":
                continue
            b = chess.Board(l["fen"])
            san = b.san(chess.Move.from_uci(l["meilleur"]))
            epd = " ".join(l["fen"].split()[:4])
            f.write(f'{epd} bm {san}; id "partie {l["partie"]} coup {l["coup"]} {l["categories"]}";\n')

    n = len(lignes)
    pc = lambda k: f"{100 * k / n:.0f} %"
    rapport = []
    rapport.append(f"Analyse de {n} parties ({sum(1 for p in parties if p['perdue'])} défaites"
                   + (f", {sum(1 for p in parties if not p['perdue'])} nulles" if a.nulles else "") + ")")
    rapport.append(f"Arbitre : Stockfish profondeur {a.profondeur} ; erreur = perte d'au moins {a.seuil:.0%} d'espérance de gain")
    rapport.append(f"Parties gâchées (le moteur a été gagnant, espérance ≥ 75 %) : {gachees} ({pc(gachees)})")
    nettes = n - cat["progressive"]
    rapport.append(f"Défaites sans erreur nette (glissement progressif) : {cat['progressive']} ({pc(cat['progressive'])})")
    pg = lambda k: f"{100 * k / max(cat['progressive'], 1):.0f} %"
    if cat["progressive"]:
        rapport.append("  phase où elles basculent (espérance durablement sous 25 %) : "
                       + ", ".join(f"{k} {bascule[k]} ({pg(bascule[k])})" for k in ("ouverture", "milieu", "finale", "table")))
    rapport.append(f"Défaites avec une erreur décisive : {nettes} ({pc(nettes)}), détaillées ci-dessous")
    rapport.append("")
    rapport.append("Erreur décisive, par catégorie (une erreur peut en avoir plusieurs ; % des erreurs décisives) :")
    noms = {"tactique": "tactique ratée (recherche)", "jugement": "le moteur se croyait bien (évaluation/horizon)",
            "temps": "jouée avec peu de réflexion", "table": "finale de 7 pièces ou moins (tables Syzygy)",
            "positionnelle": "positionnelle (aucun des cas ci-dessus)"}
    pe = lambda k: f"{100 * k / max(nettes, 1):.0f} %"
    for k in ("tactique", "jugement", "temps", "table", "positionnelle"):
        rapport.append(f"  {noms[k]:<52} {cat[k]:>4}  {pe(cat[k]):>5}")
    rapport.append("")
    rapport.append("Erreur décisive, par phase (ouverture : 8 premiers coups joués après le livre) :")
    for k in ("ouverture", "milieu", "finale", "table"):
        rapport.append(f"  {k:<12} {par_phase[k]:>4}  {pe(par_phase[k]):>5}")
    pertes = sorted((l for l in lignes if l["categories"] != "progressive"), key=lambda l: float(l["esperance_avant"]) - float(l["esperance_apres"]), reverse=True)
    rapport.append("")
    rapport.append("Les 10 erreurs les plus coûteuses :")
    for l in pertes[:10]:
        rapport.append(f"  partie {l['partie']:>4} coup {l['coup']:>3} {l['phase']:<9} {l['categories']:<20} "
                       f"joué {l['joue']} au lieu de {l['meilleur']} ({l['esperance_avant']} -> {l['esperance_apres']})")
    texte = "\n".join(rapport)
    with open(os.path.join(a.sortie, "rapport.txt"), "w", encoding="utf-8") as f:
        f.write(texte + "\n")
    print()
    print(texte)
    print(f"\nDétails : {a.sortie}/erreurs.csv ; positions : {a.sortie}/positions_critiques.epd")


if __name__ == "__main__":
    main()
