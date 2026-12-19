#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""comparer_notes.py - Qualité des notes de différents moteurs pour la génération de données.

Pour décider quand générer les données avec GrandRoque plutôt qu'avec Stockfish : on note un
échantillon de positions avec une référence très profonde (Stockfish, 1 M de nœuds par défaut),
puis avec chaque candidat à son budget de génération, et on mesure l'écart à la référence.
Le candidat dont l'écart est le plus faible donne les notes les plus justes ; à écart égal, le
plus rapide l'emporte (positions générées par heure).

  ~/venv-echecs/bin/python comparer_notes.py validation.txt \\
      --reference /usr/games/stockfish:1000000 \\
      --candidats "sf5k=/usr/games/stockfish:5000" "gr20k=$HOME/echecs-uci:20000" \\
                  "gr50k=$HOME/echecs-uci:50000" "gr100k=$HOME/echecs-uci:100000"

Entrée : fichier de positions « FEN | note | résultat » (validation.txt, sortie de
gen_donnees.py) ou une FEN par ligne. Les positions en échec et celles où un camp a déjà plus de
±1000 sont écartées (la génération ne les garde pas non plus).

Mesures, toutes du point de vue du camp au trait, notes bornées à ±1000 :
  écart moyen     |candidat − référence| en centipions
  erreur ×1000    écart des probabilités de gain sigmoïde(note / ÉCHELLE), au carré (comme la
                  perte d'entraînement : les erreurs dans les positions équilibrées comptent plus
                  que celles dans des positions déjà gagnées)
  calibrée        même erreur après multiplication des notes du candidat par le meilleur facteur
                  (colonne « facteur ») : un moteur peut noter juste sur une autre échelle de
                  centipions, ce que le paramètre d'échelle de l'entraînement corrige
  accord du signe part des positions où candidat et référence voient le même camp mieux
  temps / position  temps moyen par position (un processus) : coût de la génération

Mettre la génération en pause pendant la mesure (elle prend tous les cœurs).

RÉFÉRENCE = RÉSULTAT DES PARTIES (--reference resultat)
  Une référence Stockfish avantage Stockfish (même évaluation, même style). Avec
  --reference resultat, aucun moteur ne sert de référence : chaque candidat est jugé sur sa
  capacité à prédire le résultat réel de la partie (troisième champ du fichier), par
  l'erreur quadratique entre sigmoïde(facteur × note / ÉCHELLE) et le résultat, avec le meilleur
  facteur pour chaque candidat. Prendre des parties jouées par un tiers (validation_leela_fin.txt :
  parties de Leela) et beaucoup de positions (le résultat est bruité) :

  ~/venv-echecs/bin/python comparer_notes.py validation_leela_fin.txt -n 20000 --echelle 154 \
      --reference resultat \
      --candidats "sf5k=/usr/games/stockfish:5000" "gr100k=$HOME/gr-gen:100000"

  Lignes ajoutées : « toujours 0,5 » (aucune information) et « note du fichier » (la note
  enregistrée dans le fichier, ici celle de Leela harmonisée). Colonne « ± 2σ » : incertitude de
  l'écart avec le meilleur candidat (différences appariées, mêmes positions) ; un écart plus
  petit que cette marge n'est pas significatif.
"""
import argparse, math, os, random, sys, time
from multiprocessing import Pool

import chess
import chess.engine

BORNE = 1000


def lire_positions(chemin, n, graine, avec_resultat=False):
    """FEN retenues ; avec_resultat : liste de (fen, note du fichier, résultat), note et résultat
    du point de vue du camp au trait (le fichier les donne du point de vue des Blancs)."""
    lignes = []
    with open(chemin, encoding="utf-8", errors="replace") as f:
        for ligne in f:
            champs = [c.strip() for c in ligne.split("|")]
            if champs[0].count(" ") < 3:
                continue
            if avec_resultat:
                if len(champs) < 3:
                    continue
                try:
                    lignes.append((champs[0], int(float(champs[1])), float(champs[2])))
                except ValueError:
                    continue
            else:
                lignes.append(champs[0])
    random.Random(graine).shuffle(lignes)
    retenues = []
    for x in lignes:
        fen = x[0] if avec_resultat else x
        try:
            b = chess.Board(fen)
        except ValueError:
            continue
        if b.is_check() or b.is_game_over():
            continue
        if avec_resultat:
            if abs(x[1]) >= BORNE:
                continue
            blanc = b.turn == chess.WHITE
            retenues.append((fen, x[1] if blanc else -x[1], x[2] if blanc else 1.0 - x[2]))
        else:
            retenues.append(fen)
        if len(retenues) >= n:
            break
    return retenues


def analyser_spec(spec):
    """« [nom=]chemin:noeuds » → (nom, chemin, nœuds)"""
    nom, _, reste = spec.rpartition("=") if "=" in spec.split(":")[0] else ("", "", spec)
    chemin, _, noeuds = reste.rpartition(":")
    if not chemin or not noeuds.isdigit():
        sys.exit(f"spécification invalide : {spec} (attendu nom=chemin:noeuds)")
    chemin = os.path.expanduser(chemin)
    return (nom or os.path.basename(chemin) + "-" + noeuds, chemin, int(noeuds))


def note(engine, b, noeuds):
    info = engine.analyse(b, chess.engine.Limit(nodes=noeuds), game=object())
    if "score" not in info:
        # Budget trop petit (1 nœud…) : certains moteurs répondent sans aucune note. On prend
        # alors la recherche à profondeur 1 (évaluation + recherche des prises).
        info = engine.analyse(b, chess.engine.Limit(depth=1), game=object())
    s = info["score"].pov(b.turn).score(mate_score=10 * BORNE)
    return max(-BORNE, min(BORNE, s))


_moteurs = {}


def travail(args):
    """Note une position avec la référence et tous les candidats (un processus garde ses moteurs)."""
    fen, specs = args
    b = chess.Board(fen)
    notes, temps = [], []
    for nom, chemin, noeuds in specs:
        if nom not in _moteurs:
            e = chess.engine.SimpleEngine.popen_uci(chemin)
            if "Threads" in e.options:
                e.configure({"Threads": 1})
            if "Hash" in e.options:
                e.configure({"Hash": 16})
            _moteurs[nom] = e
        t = time.perf_counter()
        notes.append(note(_moteurs[nom], b, noeuds))
        temps.append(time.perf_counter() - t)
    return notes, temps


def proba(cp, echelle):
    return 1 / (1 + math.exp(-cp / echelle))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("positions")
    ap.add_argument("--reference", default="/usr/games/stockfish:1000000",
                    help="chemin:noeuds de la référence (défaut : Stockfish à 1 M de nœuds), "
                         "ou « resultat » : résultat réel des parties du fichier")
    ap.add_argument("--candidats", nargs="*", default=[], help="nom=chemin:noeuds …")
    ap.add_argument("--fichier", action="store_true",
                    help="ajoute la note enregistrée dans le fichier comme candidat (« fichier ») : "
                         "compare l'échelle d'un jeu de données à celle de la référence")
    ap.add_argument("-n", type=int, default=2000, help="nombre de positions (défaut 2000)")
    ap.add_argument("--echelle", type=float, default=400, help="échelle de la sigmoïde (défaut 400)")
    ap.add_argument("--processus", type=int, default=max(1, (os.cpu_count() or 2) - 2))
    ap.add_argument("--graine", type=int, default=1)
    a = ap.parse_args()

    if a.reference == "resultat":
        return par_resultat(a)
    ref = analyser_spec(a.reference)
    ref = ("référence", ref[1], ref[2])
    cands = [analyser_spec(c) for c in a.candidats]
    specs = [ref] + cands
    if a.fichier:
        pos = lire_positions(a.positions, a.n, a.graine, avec_resultat=True)
        fens = [p[0] for p in pos]
        notes_fichier = [p[1] for p in pos]       # point de vue du camp au trait, comme les moteurs
    else:
        fens = lire_positions(a.positions, a.n, a.graine)
    if not fens:
        sys.exit("aucune position utilisable")
    if not cands and not a.fichier:
        sys.exit("donner --candidats et/ou --fichier")
    print(f"{len(fens)} positions, référence {os.path.basename(ref[1])} à {ref[2]} nœuds, "
          f"{a.processus} processus")

    resultats = []
    debut = time.time()
    with Pool(a.processus) as pool:
        for i, r in enumerate(pool.imap(travail, [(f, specs) for f in fens], chunksize=4), 1):
            resultats.append(r)
            if i % 100 == 0 or i == len(fens):
                print(f"\r  {i}/{len(fens)} positions ({time.time() - debut:.0f} s)", end="", flush=True)
    print()

    if a.fichier:
        # la note du fichier devient un candidat de plus (temps nul)
        resultats = [(r[0] + [nf], r[1] + [0.0]) for r, nf in zip(resultats, notes_fichier)]
        cands = cands + [("fichier", "-", "-")]
    # On ne garde que les positions où la référence n'est pas déjà hors bornes (décidées)
    garde = [r for r in resultats if abs(r[0][0]) < BORNE]
    print(f"{len(garde)} positions dans ±{BORNE} pour la référence\n")
    print(f"{'candidat':<14}{'nœuds':>9}{'écart moyen':>13}{'erreur ×1000':>14}{'calibrée':>10}"
          f"{'facteur':>9}{'accord signe':>14}{'temps/pos.':>12}")
    lignes = []
    for k, (nom, _, noeuds) in enumerate(cands, start=1):
        ecart = sum(abs(r[0][k] - r[0][0]) for r in garde) / len(garde)
        err = 1000 * sum((proba(r[0][k], a.echelle) - proba(r[0][0], a.echelle)) ** 2 for r in garde) / len(garde)
        signes = [r for r in garde if abs(r[0][0]) >= 20]
        accord = 100 * sum((r[0][k] > 0) == (r[0][0] > 0) for r in signes) / max(1, len(signes))
        t = sum(r[1][k] for r in garde) / len(garde)
        # Erreur après mise à l'échelle : un moteur peut noter juste mais sur une autre échelle de
        # centipions (l'entraînement corrige cela par son paramètre d'échelle). On cherche le
        # facteur qui minimise l'erreur.
        def err_k(f):
            return 1000 * sum((proba(r[0][k] * f, a.echelle) - proba(r[0][0], a.echelle)) ** 2
                              for r in garde) / len(garde)
        fact = min((x / 100 for x in range(40, 251, 5)), key=err_k)
        errc = err_k(fact)
        lignes.append((errc, nom))
        print(f"{nom:<14}{noeuds:>9}{ecart:>11.1f} cp{err:>14.3f}{errc:>10.3f}{fact:>9.2f}"
              f"{accord:>13.1f} %{1000 * t:>9.1f} ms")
    meilleur = min(lignes)[1]
    print(f"\nNotes les plus proches de la référence (erreur calibrée) : {meilleur}")
    print("À erreur comparable, préférer le candidat le plus rapide (temps/pos.).")

    # Échelle par tranche de |référence| : pente candidat/référence (moindres carrés par l'origine).
    # 1,00 = même échelle ; 0,95 = notes 5 % plus petites que la référence dans cette tranche.
    tranches = [(0, 100), (100, 300), (300, 700), (700, BORNE)]
    print(f"\nÉchelle par tranche de |référence| (pente candidat / référence)")
    print(f"{'candidat':<14}" + "".join(f"{f'{lo}-{hi}':>12}" for lo, hi in tranches) + f"{'toutes':>10}")
    for k, (nom, _, _) in enumerate(cands, start=1):
        cases = []
        for lo, hi in tranches + [(0, BORNE)]:
            sel = [r for r in garde if lo <= abs(r[0][0]) < hi]
            den = sum(r[0][0] ** 2 for r in sel)
            cases.append(f"{sum(r[0][k] * r[0][0] for r in sel) / den:.3f} ({len(sel)})" if den else "-")
        print(f"{nom:<14}" + "".join(f"{c:>12}" for c in cases[:-1]) + f"{cases[-1]:>14}")

    # Même pente par seau de matériel (comme binpack : (pièces − 2) / 4, de 0 à 7), toutes
    # tranches confondues puis sous 300 : l'échelle de Stockfish dépend du matériel.
    seau_de = {}
    for f in fens:
        n = sum(ch.isalpha() for ch in f.split()[0])
        seau_de[f] = min(7, (max(n, 2) - 2) // 4)
    seaux = [seau_de[f] for f in fens]
    par_fen = {id(r): s for r, s in zip(resultats, seaux)}
    print(f"\nÉchelle par seau de matériel (pente candidat / référence ; entre parenthèses : |réf| < 300)")
    print(f"{'candidat':<14}" + "".join(f"{f'seau {b}':>20}" for b in range(8)))
    for k, (nom, _, _) in enumerate(cands, start=1):
        cases = []
        for b in range(8):
            sel = [r for r in garde if par_fen[id(r)] == b]
            bas = [r for r in sel if abs(r[0][0]) < 300]
            def pente(t):
                den = sum(r[0][0] ** 2 for r in t)
                return f"{sum(r[0][k] * r[0][0] for r in t) / den:.3f}" if den else "-"
            cases.append(f"{pente(sel)} ({pente(bas)}) {len(sel)}")
        print(f"{nom:<14}" + "".join(f"{c:>20}" for c in cases))


def par_resultat(a):
    """Juge chaque candidat sur la prédiction du résultat réel des parties."""
    cands = [analyser_spec(c) for c in a.candidats]
    pos = lire_positions(a.positions, a.n, a.graine, avec_resultat=True)
    if not pos:
        sys.exit("aucune position utilisable (format attendu : FEN | note | résultat)")
    nul = 100 * sum(r == 0.5 for _, _, r in pos) / len(pos)
    print(f"{len(pos)} positions, référence : résultat des parties ({nul:.1f} % de nulles), "
          f"échelle {a.echelle:g}, {a.processus} processus")
    resultats = []
    debut = time.time()
    with Pool(a.processus) as pool:
        travaux = [(fen, cands) for fen, _, _ in pos]
        for i, r in enumerate(pool.imap(travail, travaux, chunksize=4), 1):
            resultats.append(r)
            if i % 100 == 0 or i == len(pos):
                print(f"\r  {i}/{len(pos)} positions ({time.time() - debut:.0f} s)", end="", flush=True)
    print("\n")

    res = [r for _, _, r in pos]
    series = [("toujours 0,5", None, None, [0] * len(pos))]
    series.append(("note du fichier", "-", None, [n for _, n, _ in pos]))
    for k, (nom, _, noeuds) in enumerate(cands):
        series.append((nom, noeuds, sum(t[1][k] for t in resultats) / len(resultats),
                       [t[0][k] for t in resultats]))

    def erreurs(notes, f):
        return [(proba(n * f, a.echelle) - r) ** 2 for n, r in zip(notes, res)]

    calc = []
    for nom, noeuds, t, notes in series:
        brute = 1000 * sum(erreurs(notes, 1.0)) / len(res)
        if nom == "toujours 0,5":
            fact = 1.0
        else:
            fact = min((x / 100 for x in range(20, 301, 5)),
                       key=lambda f: sum(erreurs(notes, f)))
        e = erreurs(notes, fact)
        calc.append((nom, noeuds, t, brute, fact, e))
    meilleur = min(calc[1:], key=lambda c: sum(c[5]))
    print(f"{'candidat':<16}{'nœuds':>9}{'erreur ×1000':>14}{'calibrée':>10}{'facteur':>9}"
          f"{'écart au meilleur':>19}{'± 2σ':>8}{'temps/pos.':>12}")
    for nom, noeuds, t, brute, fact, e in calc:
        n = len(e)
        d = [x - y for x, y in zip(e, meilleur[5])]
        moy = sum(d) / n
        sd = math.sqrt(max(0.0, sum((x - moy) ** 2 for x in d) / (n - 1))) if n > 1 else 0.0
        tps = f"{1000 * t:>9.1f} ms" if t is not None else f"{'':>12}"
        nd = f"{noeuds}" if noeuds is not None else ""
        print(f"{nom:<16}{nd:>9}{brute:>14.3f}{1000 * sum(e) / n:>10.3f}{fact:>9.2f}"
              f"{1000 * moy:>+19.3f}{2000 * sd / math.sqrt(n):>8.3f}{tps}")
    print(f"\nMeilleure prédiction du résultat (erreur calibrée) : {meilleur[0]}")
    print("Un écart au meilleur plus petit que sa marge ± 2σ n'est pas significatif.")


if __name__ == "__main__":
    main()
