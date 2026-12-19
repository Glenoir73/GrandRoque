#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""cote_ccrl.py - Estime la cote CCRL d'un moteur à partir d'un tournoi « gauntlet » contre des
moteurs classés (PGN de match_ccrl.sh) : résultat contre chacun, puis la cote R pour laquelle le
score attendu contre tous les adversaires égale le score obtenu (méthode de la performance).

  cote_ccrl.py match_ccrl.pgn moteurs_ccrl.txt [--moteur echecs]
"""
import argparse, math, re, sys


def lire_cotes(chemin):
    cotes = {}
    for ligne in open(chemin, encoding="utf-8"):
        ligne = ligne.split("#")[0].split()
        if len(ligne) >= 2:
            cotes[ligne[0]] = float(ligne[1])
    return cotes


def lire_parties(chemin):
    entetes = {}
    for ligne in open(chemin, encoding="utf-8", errors="replace"):
        m = re.match(r'\[(\w+) "(.*)"\]', ligne)
        if m:
            entetes[m.group(1)] = m.group(2)
        elif ligne.strip() == "" and "Result" in entetes:
            yield entetes
            entetes = {}
    if "Result" in entetes:
        yield entetes


def attendu(r, adv):
    return 1 / (1 + 10 ** ((adv - r) / 400))


def ecart(s):
    s = min(max(s, 0.001), 0.999)
    return -400 * math.log10(1 / s - 1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("pgn")
    ap.add_argument("cotes")
    ap.add_argument("--moteur", default="echecs")
    a = ap.parse_args()
    cotes = lire_cotes(a.cotes)
    res = {}   # adversaire -> [victoires, nulles, défaites]
    for p in lire_parties(a.pgn):
        b, n, r = p.get("White"), p.get("Black"), p.get("Result")
        if a.moteur not in (b, n) or r not in ("1-0", "0-1", "1/2-1/2"):
            continue
        adv = n if b == a.moteur else b
        if adv not in cotes:
            continue
        v = res.setdefault(adv, [0, 0, 0])
        if r == "1/2-1/2":
            v[1] += 1
        elif (r == "1-0") == (b == a.moteur):
            v[0] += 1
        else:
            v[2] += 1
    if not res:
        sys.exit(f"aucune partie de « {a.moteur} » contre un moteur de {a.cotes}")

    print(f"{'adversaire':<12}{'cote':>6}{'parties':>9}{'+':>6}{'=':>6}{'-':>6}{'score':>8}{'écart':>8}{'perf.':>7}")
    total, points, adv_parties = 0, 0.0, []
    for adv in sorted(res, key=lambda x: cotes[x]):
        v, nl, d = res[adv]
        n = v + nl + d
        s = (v + nl / 2) / n
        total += n
        points += v + nl / 2
        adv_parties += [cotes[adv]] * n
        print(f"{adv:<12}{cotes[adv]:>6.0f}{n:>9}{v:>6}{nl:>6}{d:>6}{100 * s:>7.1f}%{ecart(s):>+8.0f}{cotes[adv] + ecart(s):>7.0f}")

    # Performance : cote R telle que la somme des scores attendus = points obtenus (bissection)
    bas, haut = 1000.0, 5000.0
    for _ in range(60):
        r = (bas + haut) / 2
        if sum(attendu(r, c) for c in adv_parties) < points:
            bas = r
        else:
            haut = r
    r = (bas + haut) / 2
    # Marge à 95 % approchée : écart-type du score, nulles comprises
    gains = sum(x[0] for x in res.values()); nulles = sum(x[1] for x in res.values())
    s = points / total
    var = (gains / total) * (1 - s) ** 2 + (nulles / total) * (0.5 - s) ** 2 \
        + ((total - gains - nulles) / total) * s ** 2
    pente = 400 / math.log(10) / max(s * (1 - s), 1e-6)
    marge = 1.96 * math.sqrt(var / total) * pente
    print(f"\n{total} parties, {100 * s:.1f} % des points. Cote CCRL Blitz estimée : {r:.0f} ± {marge:.0f}")


if __name__ == "__main__":
    main()
