#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""spsa.py - Réglage automatique des paramètres de recherche par SPSA, avec fastchess.

À chaque itération, tous les paramètres sont décalés ensemble au hasard de ±c : le moteur « plus »
(θ + c·Δ) joue contre le moteur « moins » (θ − c·Δ) un petit lot de parties (paires d'ouvertures,
couleurs alternées). Selon qui gagne, chaque paramètre avance dans la direction du gagnant.
Sur des centaines d'itérations, les bruits se compensent et θ converge vers de bons réglages,
tous paramètres ensemble (ce que des SPRT un par un ne peuvent pas faire).

    ./spsa.py                         # 40 000 parties, reprend automatiquement s'il a été arrêté
    PARTIES=60000 ./spsa.py           # budget total
    PAUSE_GEN=1 nohup ./spsa.py > spsa.out 2>&1 &

Variables : MOTEUR (~/echecs-uci), CADENCE (8+0.08), FILS (cœurs − 2), PARTIES (40000),
LOT (parties par itération, défaut 2 × FILS), PARAMS (spsa_parametres.txt), ETAT (spsa_etat.json),
PAUSE_GEN=1 (suspend la génération de positions pendant le réglage), OPTIONS (options fixes données
aux deux moteurs, par exemple OPTIONS="NulVerif=0" pour régler les autres paramètres sans elle),
JOURNAL (resultats_tests/spsa.log).

Résultats : resultats_tests/spsa.log (une ligne par itération) et spsa_etat.json (θ courant).
À la fin, la ligne d'options à vérifier par un SPRT est affichée, par exemple :
    ./tester.sh spsa "RfpMarge=55 LmrDecal=2100 …" ""
Ligne d'options d'un état (noms actuels, même pour un état d'avant le renommage des options R2…) :
    ./spsa.py --options spsa_1536_etat.json
Formules (comme OpenBench) : c_k = c / k^0,101, a_k = a / (A + k)^0,602 avec A = N / 10,
c et a choisis pour donner c_fin et r_fin à la dernière itération ; θ_i += a_k·(V − D) / (c_k·Δ_i).
"""
import json
import math
import os
import random
import re
import signal
import subprocess
import sys
import time

ICI = os.path.dirname(os.path.abspath(__file__))
MOTEUR = os.path.expanduser(os.environ.get("MOTEUR", "~/echecs-uci"))
CADENCE = os.environ.get("CADENCE", "8+0.08")
FILS = int(os.environ.get("FILS", max(1, (os.cpu_count() or 4) - 2)))
PARTIES = int(os.environ.get("PARTIES", 40000))
LOT = int(os.environ.get("LOT", 2 * FILS))
LOT += LOT % 2                                    # nombre pair : paires d'ouvertures
PARAMS = os.environ.get("PARAMS", os.path.join(ICI, "spsa_parametres.txt"))
ETAT = os.environ.get("ETAT", os.path.join(ICI, "spsa_etat.json"))
LIVRE = os.environ.get("LIVRE", os.path.join(ICI, "ouvertures.epd"))
FASTCHESS = os.environ.get("FASTCHESS") or (os.path.join(ICI, "fastchess", "fastchess")
                                            if os.path.exists(os.path.join(ICI, "fastchess", "fastchess")) else "fastchess")
JOURNAL = os.environ.get("JOURNAL", os.path.join(ICI, "resultats_tests", "spsa.log"))
FIXES = [f"option.{o}" for o in os.environ.get("OPTIONS", "").split()]
ALPHA, GAMMA = 0.602, 0.101


# Anciens noms d'options (jusqu'au 14 décembre 2026 : préfixe R2 de la « recherche 2 ») : les états
# et journaux de SPSA d'avant le renommage restent lisibles.
ANCIENS_NOMS = {"R2Sans": "Desactiver", "R2Bonus": "HistBonus", "R2BonusMax": "HistBonusMax",
                "R2Malus": "HistMalus", "R2MalusMax": "HistMalusMax", "NnueAspiration": "Aspiration"}


def nom_actuel(nom):
    if nom in ANCIENS_NOMS:
        return ANCIENS_NOMS[nom]
    return nom[2:] if nom.startswith("R2") and nom[2:3].isupper() else nom


def lire_params(chemin):
    params = []
    for ligne in open(chemin, encoding="utf-8"):
        ligne = ligne.split("#")[0].split()
        if not ligne:
            continue
        nom, depart, mini, maxi, c_fin, r_fin = ligne
        params.append(dict(nom=nom_actuel(nom), depart=float(depart), min=float(mini), max=float(maxi),
                           c_fin=float(c_fin), r_fin=float(r_fin)))
    return params


def entier(x, p):
    return int(min(p["max"], max(p["min"], math.floor(x + 0.5))))


def options(theta, params):
    return " ".join(f"{p['nom']}={entier(theta[p['nom']], p)}" for p in params)


def jouer(plus, moins, params):
    """Un lot de parties entre plus et moins ; renvoie (victoires de plus, défaites, nulles)."""
    cmd = [FASTCHESS,
           "-engine", f"cmd={MOTEUR}", "name=plus", *FIXES, *[f"option.{p['nom']}={entier(plus[p['nom']], p)}" for p in params],
           "-engine", f"cmd={MOTEUR}", "name=moins", *FIXES, *[f"option.{p['nom']}={entier(moins[p['nom']], p)}" for p in params],
           "-each", f"tc={CADENCE}", "option.Hash=16", "option.Threads=1",
           "-openings", f"file={LIVRE}", f"format={'pgn' if LIVRE.endswith('.pgn') else 'epd'}", "order=random", f"start={random.randint(1, 50000)}",
           "-rounds", str(LOT // 2), "-games", "2", "-repeat", "-recover",
           "-concurrency", str(FILS)]
    sortie = subprocess.run(cmd, capture_output=True, text=True).stdout
    lignes = re.findall(r"Games: (\d+), Wins: (\d+), Losses: (\d+), Draws: (\d+)", sortie)
    if not lignes:
        raise RuntimeError("fastchess n'a rendu aucun résultat :\n" + sortie[-2000:])
    _, v, d, n = map(int, lignes[-1])
    return v, d, n


def main():
    for chemin, quoi in ((MOTEUR, "moteur (variable MOTEUR)"), (LIVRE, "livre d'ouvertures (LIVRE)"), (PARAMS, "paramètres (PARAMS)")):
        if not os.path.exists(chemin):
            sys.exit(f"introuvable : {chemin} — {quoi}")
    params = lire_params(PARAMS)
    noms = [p["nom"] for p in params]
    N = max(1, PARTIES // LOT)                    # itérations
    A = N / 10

    if os.path.exists(ETAT):
        etat = json.load(open(ETAT))
        etat["theta"] = {nom_actuel(k): v for k, v in etat["theta"].items()}
        if sorted(etat["theta"]) != sorted(noms) or etat.get("N") != N:
            sys.exit(f"{ETAT} ne correspond pas aux paramètres ou au budget actuels : "
                     "le supprimer pour repartir de zéro (ou remettre PARTIES/LOT d'origine).")
        print(f"Reprise à l'itération {etat['k'] + 1}/{N}")
    else:
        etat = {"k": 0, "N": N, "theta": {p["nom"]: p["depart"] for p in params}, "parties": 0, "bilan": [0, 0, 0]}

    if os.environ.get("PAUSE_GEN") == "1":
        subprocess.run(["pkill", "-STOP", "-f", "gen_donnees.py"])
        subprocess.run(["pkill", "-STOP", "stockfish"])
        print("génération suspendue pendant le réglage")

    def reprendre_generation(*_):
        if os.environ.get("PAUSE_GEN") == "1":
            subprocess.run(["pkill", "-CONT", "stockfish"])
            subprocess.run(["pkill", "-CONT", "-f", "gen_donnees.py"])
            print("génération reprise")
    signal.signal(signal.SIGTERM, lambda *a: (reprendre_generation(), sys.exit(0)))

    os.makedirs(os.path.dirname(JOURNAL), exist_ok=True)
    print(f"SPSA : {len(params)} paramètres, {N} itérations de {LOT} parties ({N * LOT} parties), {CADENCE}, {FILS} parties simultanées")
    try:
        while etat["k"] < N:
            k = etat["k"] + 1
            theta = etat["theta"]
            delta, ck, plus, moins = {}, {}, {}, {}
            for p in params:
                c = p["c_fin"] * N ** GAMMA
                ck[p["nom"]] = c / k ** GAMMA
                delta[p["nom"]] = random.choice((-1, 1))
                plus[p["nom"]] = theta[p["nom"]] + ck[p["nom"]] * delta[p["nom"]]
                moins[p["nom"]] = theta[p["nom"]] - ck[p["nom"]] * delta[p["nom"]]
            t0 = time.time()
            v, d, n = jouer(plus, moins, params)
            for p in params:
                a = p["r_fin"] * p["c_fin"] ** 2 * (A + N) ** ALPHA
                ak = a / (A + k) ** ALPHA
                x = theta[p["nom"]] + ak * (v - d) / (ck[p["nom"]] * delta[p["nom"]])
                theta[p["nom"]] = min(p["max"], max(p["min"], x))
            etat["k"] = k
            etat["parties"] += v + d + n
            etat["bilan"] = [etat["bilan"][0] + v, etat["bilan"][1] + d, etat["bilan"][2] + n]
            json.dump(etat, open(ETAT + ".tmp", "w"), indent=1)
            os.replace(ETAT + ".tmp", ETAT)
            ligne = (f"{k}/{N} plus {v}-{d}-{n} ({time.time() - t0:.0f} s) | "
                     + " ".join(f"{nm}={theta[nm]:.1f}" for nm in noms))
            with open(JOURNAL, "a") as f:
                f.write(ligne + "\n")
            if k % 10 == 0 or k == N:
                print(ligne, flush=True)
    finally:
        reprendre_generation()

    print("\nRéglage terminé. Valeurs trouvées (à vérifier par un SPRT contre les réglages actuels) :")
    fixes = os.environ.get("OPTIONS", "")
    print(f'./tester.sh spsa "{(fixes + " ") if fixes else ""}{options(etat["theta"], params)}" "{fixes}"'
          if not fixes else f'./tester.sh spsa "{fixes} {options(etat["theta"], params)}" ""')


def ligne_options(chemin_etat):
    """./spsa.py --options [état.json] : la ligne d'options θ arrondie (noms actuels), pour tester.sh."""
    theta = json.load(open(chemin_etat))["theta"]
    print(" ".join(f"{nom_actuel(k)}={math.floor(v + 0.5)}" for k, v in theta.items()))


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--options":
        ligne_options(sys.argv[2] if len(sys.argv) > 2 else ETAT)
    else:
        main()
