#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fait jouer deux moteurs UCI l'un contre l'autre et rend un ecart d'Elo avec sa marge.

    uci/match.py --a ./echecs-uci --b /usr/games/stockfish --parties 100 --temps 0.5
    uci/match.py --a ./echecs-uci --b ./echecs-uci-ancien --parties 200 --temps 0.2

C'EST LA RAISON D'ETRE DE L'ADAPTATEUR UCI. Le moteur est annonce a ~2600 Elo, mais ce chiffre
vient d'un tuning, pas d'un match. Ici on mesure, et on dit la marge d'erreur — sans quoi
« +12 Elo » sur quarante parties ne veut rien dire.

TROIS PRECAUTIONS QUI CHANGENT LE RESULTAT

1. Les couleurs ALTERNENT, et chaque ouverture est jouee DEUX FOIS, une par camp. Les Blancs
   ont un avantage reel ; sans cela on mesurerait surtout qui a eu les Blancs.

2. Les parties partent d'OUVERTURES VARIEES. Deux moteurs deterministes partant de la position
   initiale rejouent exactement la meme partie autant de fois qu'on les lance : le resultat
   serait 100 % ou 0 %, et ne dirait rien. La liste ci-dessous est courte mais suffit a
   diversifier ; pour un vrai match, passer --ouvertures avec un fichier d'EPD ou de FEN.

3. La MARGE est calculee et affichee. Un ecart plus petit que sa marge n'est pas un ecart.
"""
import argparse
import math
import random
import sys
import time

# python-chess est la seule dependance, et son absence est le premier obstacle rencontre sur
# une machine neuve. Un ModuleNotFoundError brut n'aide pas : on dit quoi taper, et on tient
# compte de ce que les Ubuntu recentes refusent « pip install » dans le Python du systeme
# (PEP 668).
try:
    import chess
    import chess.engine
except ModuleNotFoundError:
    sys.exit(
        "python-chess est requis et absent.\n"
        "\n"
        "ATTENTION : il n'y a PAS de paquet « python3-chess » chez Debian ni Ubuntu. Le seul\n"
        "paquet au nom proche, « pychess », est un client graphique sans aucun rapport.\n"
        "\n"
        "  sudo apt install python3-venv            # si absent\n"
        "  python3 -m venv ~/.venv-echecs\n"
        "  ~/.venv-echecs/bin/pip install chess\n"
        "\n"
        "puis lancer ce script avec le Python de cet environnement :\n"
        "\n"
        "  ~/.venv-echecs/bin/python %s ...\n"
        "\n"
        "Plus court, mais cela ecrit dans le Python du systeme, ce que les Ubuntu recentes\n"
        "refusent sans ce drapeau (PEP 668) :\n"
        "\n"
        "  pip install --break-system-packages chess\n"
        "\n"
        "Teste avec python-chess 1.11."
        % __file__
    )

# Ouvertures courantes, trois a quatre demi-coups : assez pour diversifier, pas assez pour
# avantager un camp. Chacune sera jouee une fois par couleur.
OUVERTURES = [
    "e2e4 e7e5", "e2e4 c7c5", "e2e4 e7e6", "e2e4 c7c6",
    "d2d4 d7d5", "d2d4 g8f6", "d2d4 e7e6", "d2d4 f7f5",
    "g1f3 d7d5", "c2c4 e7e5", "c2c4 g8f6", "b1c3 d7d5",
    "e2e4 d7d5", "d2d4 c7c5", "g1f3 g8f6", "c2c4 c7c5",
]


def elo_depuis_score(score):
    """Ecart d'Elo correspondant a un score entre 0 et 1."""
    if score <= 0:
        return float("-inf")
    if score >= 1:
        return float("inf")
    return -400.0 * math.log10(1.0 / score - 1.0)


def marge_elo(victoires, nulles, defaites):
    """Demi-largeur de l'intervalle de confiance a 95 % sur l'ecart d'Elo.

    Approximation normale sur le score par partie (victoire 1, nulle 0,5, defaite 0), puis
    propagation a l'echelle Elo par la derivee. Ce n'est pas du BayesElo — qui exploiterait la
    correlation des paires de couleurs — mais c'est honnete et cela suffit a repondre a la
    seule question qui compte : l'ecart observe est-il plus grand que le bruit ?
    """
    n = victoires + nulles + defaites
    if n == 0:
        return float("inf")
    score = (victoires + 0.5 * nulles) / n
    if score <= 0 or score >= 1:
        return float("inf")
    # Variance du score d'une partie, puis de la moyenne.
    moyenne_carres = (victoires * 1.0 + nulles * 0.25) / n
    variance = max(moyenne_carres - score * score, 1e-12) / n
    ecart_type = math.sqrt(variance)
    # d(Elo)/d(score) = 400 / (ln(10) * score * (1 - score))
    derivee = 400.0 / (math.log(10) * score * (1.0 - score))
    return 1.96 * ecart_type * derivee


def analyser_cadence(texte):
    """« 120+1 » -> (120.0, 1.0). « 60 » -> (60.0, 0.0)."""
    texte = texte.strip()
    if "+" in texte:
        base, inc = texte.split("+", 1)
    else:
        base, inc = texte, "0"
    try:
        base, inc = float(base), float(inc)
    except ValueError:
        sys.exit(f"cadence illisible : « {texte} » (attendu BASE+INC, par exemple 120+1)")
    if base <= 0:
        sys.exit("la base de la cadence doit etre positive")
    return base, inc


def jouer_partie_pendule(moteur_blancs, cad_blancs, moteur_noirs, cad_noirs,
                         ouverture, coups_max, jeton_partie):
    """Une partie a la PENDULE, chaque camp avec sa base et son increment.

    POURQUOI CE MODE EXISTE A COTE DU TEMPS FIXE
    Un temps fixe par coup (« go movetime ») n'est pas une cadence : le moteur ne peut pas
    reflechir plus longtemps dans une position critique et moins dans une position forcee,
    puisque son budget est impose coup par coup. Trois consequences.

    1. La gestion du temps du moteur n'est JAMAIS exercee. C'est pourtant du code qui peut
       etre faux, et dont la faute se paie par une perte au temps.
    2. Les listes publiees (CCRL et compagnie) jouent a la pendule. Un chiffre obtenu a temps
       fixe n'est pas comparable au leur.
    3. Le UCI_Elo de Stockfish est calibre a 120 s + 1 s, c'est-a-dire a la pendule.

    La perte au temps est appliquee, et annoncee : c'est un resultat, pas un incident.
    """
    plateau = chess.Board()
    for uci in ouverture.split():
        plateau.push(chess.Move.from_uci(uci))

    base_b, inc_b = cad_blancs
    base_n, inc_n = cad_noirs
    pendule = {chess.WHITE: base_b, chess.BLACK: base_n}
    coups = 0

    while not plateau.is_game_over(claim_draw=True) and coups < coups_max:
        blancs = (plateau.turn == chess.WHITE)
        moteur = moteur_blancs if blancs else moteur_noirs
        limite = chess.engine.Limit(white_clock=max(pendule[chess.WHITE], 0.0),
                                    black_clock=max(pendule[chess.BLACK], 0.0),
                                    white_inc=inc_b, black_inc=inc_n)
        debut = time.monotonic()
        resultat = moteur.play(plateau, limite, game=jeton_partie)
        ecoule = time.monotonic() - debut

        pendule[plateau.turn] -= ecoule
        if pendule[plateau.turn] < 0:
            # Drapeau tombe. On le signale : une perte au temps repetee designe un defaut de
            # gestion du temps, et non une faiblesse de jeu.
            return ("0-1" if blancs else "1-0"), ("temps", "blancs" if blancs else "noirs")
        pendule[plateau.turn] += (inc_b if blancs else inc_n)

        if resultat.move is None or resultat.move not in plateau.legal_moves:
            return ("0-1" if blancs else "1-0"), ("illegal", "blancs" if blancs else "noirs")
        plateau.push(resultat.move)
        coups += 1

    if plateau.is_game_over(claim_draw=True):
        return plateau.result(claim_draw=True), None
    return "1/2-1/2", None


def jouer_partie(moteur_blancs, limite_blancs, moteur_noirs, limite_noirs,
                 ouverture, coups_max, jeton_partie):
    """Une partie. CHAQUE camp a SA limite.

    Cette signature est le resultat d'un defaut qui a rendu un match entier inutilisable.
    L'ancienne version recevait UNE limite et l'appliquait aux deux moteurs : un handicap
    « A a six fois plus de temps que B » donnait en realite les six secondes aux DEUX quand A
    avait les Blancs, et la cadence rapide aux DEUX quand A avait les Noirs. Le handicap
    n'existait pas, et l'outil annoncait tranquillement un ecart d'Elo calcule sur du bruit.
    Une limite par camp, passee explicitement, rend la faute impossible a refaire.

    'jeton_partie' est passe a python-chess comme identifiant de partie : il envoie alors
    « ucinewgame » a chaque nouvelle partie, ce qui vide la table de transposition. Sans cela
    une partie herite de ce que la precedente a mis en cache, et les parties ne sont plus
    independantes — ce qui fausse la marge d'erreur, laquelle suppose justement qu'elles le sont.
    """
    plateau = chess.Board()
    for uci in ouverture.split():
        plateau.push(chess.Move.from_uci(uci))

    coups = 0
    while not plateau.is_game_over(claim_draw=True) and coups < coups_max:
        if plateau.turn == chess.WHITE:
            moteur, limite = moteur_blancs, limite_blancs
        else:
            moteur, limite = moteur_noirs, limite_noirs
        resultat = moteur.play(plateau, limite, game=jeton_partie)
        if resultat.move is None or resultat.move not in plateau.legal_moves:
            # Un moteur qui rend un coup illegal perd la partie : c'est la regle des tournois,
            # et cela rend le defaut visible au lieu de faire planter le match.
            blancs = (plateau.turn == chess.WHITE)
            return ("0-1" if blancs else "1-0"), ("illegal", "blancs" if blancs else "noirs")
        plateau.push(resultat.move)
        coups += 1

    if plateau.is_game_over(claim_draw=True):
        return plateau.result(claim_draw=True), None
    return "1/2-1/2", None    # plafond de coups atteint : compte comme une nulle


def main():
    ap = argparse.ArgumentParser(description="Match entre deux moteurs UCI.")
    ap.add_argument("--a", required=True, help="chemin du moteur A")
    ap.add_argument("--b", required=True, help="chemin du moteur B")
    ap.add_argument("--parties", type=int, default=40, help="nombre de parties (defaut 40)")
    ap.add_argument("--temps", type=float, default=0.3,
                    help="secondes par coup (defaut 0,3)")
    ap.add_argument("--temps-b", type=float, default=None,
                    help="secondes par coup pour B, s'il doit differer de A")
    ap.add_argument("--profondeur", type=int, default=None,
                    help="profondeur fixe au lieu d'un temps")
    ap.add_argument("--cadence", default=None, metavar="BASE+INC",
                    help="joue a la PENDULE plutot qu'a temps fixe, par exemple 120+1 "
                         "(120 s plus 1 s par coup). C'est la seule facon d'obtenir un "
                         "chiffre comparable aux listes publiees, et la seule qui exerce la "
                         "gestion du temps du moteur. Le UCI_Elo de Stockfish est calibre "
                         "a 120+1.")
    ap.add_argument("--cadence-b", default=None, metavar="BASE+INC", dest="cadence_b",
                    help="cadence de B si elle doit differer de celle de A")
    ap.add_argument("--profondeur-b", type=int, default=None,
                    dest="profondeur_b",
                    help="profondeur de B si elle doit differer de celle de A. Un handicap "
                         "en profondeur est le meilleur moyen de VALIDER l'outil : il ne "
                         "depend ni de la charge de la machine ni du temps de demarrage.")
    ap.add_argument("--coups-max", type=int, default=200,
                    help="plafond de coups par partie (defaut 200)")
    ap.add_argument("--ouvertures", default=None,
                    help="fichier d'ouvertures, une suite de coups UCI par ligne")
    ap.add_argument("--graine", type=int, default=1, help="graine de melange des ouvertures")
    ap.add_argument("--option-a", action="append", default=[], dest="option_a",
                    metavar="NOM=VALEUR", help="option UCI a poser sur A (repetable)")
    ap.add_argument("--option-b", action="append", default=[], dest="option_b",
                    metavar="NOM=VALEUR",
                    help="option UCI a poser sur B (repetable). C'est ce qui rend l'outil "
                         "utile face a une reference : Stockfish non bride gagnerait 100 a 0 "
                         "et n'apprendrait rien. Le CALIBRER donne un point de comparaison : "
                         "--option-b UCI_LimitStrength=true --option-b UCI_Elo=2600")
    args = ap.parse_args()

    ouvertures = OUVERTURES
    if args.ouvertures:
        with open(args.ouvertures, encoding="utf-8") as f:
            ouvertures = [l.strip() for l in f if l.strip() and not l.startswith("#")]
    random.Random(args.graine).shuffle(ouvertures)

    def limite(pour_b):
        """La limite d'UN moteur. Appelee deux fois, une par moteur, jamais partagee."""
        if args.profondeur:
            p = args.profondeur_b if (pour_b and args.profondeur_b is not None) else args.profondeur
            return chess.engine.Limit(depth=p)
        t = args.temps_b if (pour_b and args.temps_b is not None) else args.temps
        return chess.engine.Limit(time=t)

    if args.cadence and (args.profondeur or args.temps_b is not None):
        sys.exit("--cadence ne se combine pas avec --profondeur ni --temps-b")
    cadence_a = analyser_cadence(args.cadence) if args.cadence else None
    cadence_b = analyser_cadence(args.cadence_b) if args.cadence_b else cadence_a

    limite_a = limite(pour_b=False)
    limite_b = limite(pour_b=True)

    print(f"A : {args.a}")
    print(f"B : {args.b}")
    if args.cadence:
        if cadence_b != cadence_a:
            print(f"pendule {args.cadence} pour A contre {args.cadence_b} pour B, "
                  f"{args.parties} parties\n")
        else:
            print(f"pendule {args.cadence}, {args.parties} parties\n")
    elif args.profondeur:
        if args.profondeur_b is not None:
            print(f"profondeur {args.profondeur} pour A contre {args.profondeur_b} pour B, "
                  f"{args.parties} parties\n")
        else:
            print(f"profondeur fixe {args.profondeur}, {args.parties} parties\n")
    elif args.temps_b is not None:
        print(f"{args.temps} s/coup pour A contre {args.temps_b} s/coup pour B, "
              f"{args.parties} parties\n")
    else:
        print(f"{args.temps} s/coup, {args.parties} parties\n")

    victoires = nulles = defaites = 0
    pertes_au_temps = 0
    depart = time.monotonic()

    def poser_options(moteur, couples, nom):
        """Pose les options UCI demandees, en refusant celles que le moteur ne declare pas.

        Un moteur UCI ignore SILENCIEUSEMENT une option inconnue. Sans ce controle, une faute
        de frappe — « UCI_ELO » au lieu de « UCI_Elo » — donnerait un adversaire a pleine
        force et un ecart d'Elo faux, sans le moindre avertissement. On echoue plutot que de
        mesurer n'importe quoi.
        """
        for couple in couples:
            if "=" not in couple:
                sys.exit(f"option mal formee pour {nom} : « {couple} » (attendu NOM=VALEUR)")
            cle, valeur = couple.split("=", 1)
            cle, valeur = cle.strip(), valeur.strip()
            if cle not in moteur.options:
                connues = ", ".join(sorted(moteur.options)) or "(aucune)"
                sys.exit(f"le moteur {nom} ne declare pas l'option « {cle} ».\n"
                         f"  options declarees : {connues}")
            type_option = moteur.options[cle].type
            if type_option == "check":
                converti = valeur.lower() in ("true", "1", "oui", "yes")
            elif type_option == "spin":
                converti = int(valeur)
            else:
                converti = valeur
            moteur.configure({cle: converti})
            print(f"  option {nom} : {cle} = {converti}")

    with chess.engine.SimpleEngine.popen_uci(args.a, timeout=20) as a, \
         chess.engine.SimpleEngine.popen_uci(args.b, timeout=20) as b:
        poser_options(a, args.option_a, "A")
        poser_options(b, args.option_b, "B")
        if args.option_a or args.option_b:
            print()
        for i in range(args.parties):
            ouverture = ouvertures[(i // 2) % len(ouvertures)]
            # Paire de couleurs : la meme ouverture jouee une fois dans chaque sens.
            a_aux_blancs = (i % 2 == 0)
            # Un objet distinct par partie : python-chess y voit une nouvelle partie et
            # envoie « ucinewgame » aux deux moteurs.
            jeton = object()
            if cadence_a:
                if a_aux_blancs:
                    resultat, cause = jouer_partie_pendule(
                        a, cadence_a, b, cadence_b, ouverture, args.coups_max, jeton)
                else:
                    resultat, cause = jouer_partie_pendule(
                        b, cadence_b, a, cadence_a, ouverture, args.coups_max, jeton)
            elif a_aux_blancs:
                resultat, cause = jouer_partie(a, limite_a, b, limite_b,
                                               ouverture, args.coups_max, jeton)
            else:
                resultat, cause = jouer_partie(b, limite_b, a, limite_a,
                                               ouverture, args.coups_max, jeton)
            if cause and cause[0] == "temps":
                pertes_au_temps += 1

            if resultat == "1/2-1/2":
                nulles += 1
                issue = "="
            else:
                gagnant_blancs = (resultat == "1-0")
                a_gagne = (gagnant_blancs == a_aux_blancs)
                if a_gagne:
                    victoires += 1
                    issue = "A"
                else:
                    defaites += 1
                    issue = "B"
            mention = f"  [{cause[0]} : {cause[1]}]" if cause else ""
            print(f"  partie {i + 1:>3}/{args.parties}  A={'blancs' if a_aux_blancs else 'noirs'}"
                  f"  {resultat:<8} -> {issue}   (A {victoires} / = {nulles} / B {defaites})"
                  f"{mention}")

    n = victoires + nulles + defaites
    score = (victoires + 0.5 * nulles) / n if n else 0.0
    ecart = elo_depuis_score(score)
    marge = marge_elo(victoires, nulles, defaites)
    minutes = (time.monotonic() - depart) / 60

    print(f"\n{'=' * 62}")
    if pertes_au_temps:
        print(f"  ATTENTION : {pertes_au_temps} partie(s) perdue(s) AU TEMPS. Une perte au "
              f"temps\n             repetee designe un defaut de gestion du temps, pas une "
              f"faiblesse de jeu.")
    print(f"  A : {victoires} victoires, {nulles} nulles, {defaites} defaites "
          f"sur {n} parties")
    print(f"  score de A : {score * 100:.1f} %")
    if math.isinf(ecart):
        print("  ecart d'Elo : non mesurable (score de 0 % ou 100 %) — "
              "il faut plus de parties, ou des adversaires moins inegaux")
    else:
        print(f"  ecart d'Elo : {ecart:+.0f} ± {marge:.0f}   (A par rapport a B, 95 %)")
        if abs(ecart) < marge:
            print("  -> l'ecart est PLUS PETIT que sa marge : ce match ne permet pas de")
            print("     conclure. Il en faut davantage.")
    print(f"  duree : {minutes:.1f} min")
    print(f"{'=' * 62}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
