#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Valide l'adaptateur UCI avec python-chess, c'est-a-dire avec une implementation du
protocole ECRITE PAR QUELQU'UN D'AUTRE.

C'est tout l'interet : un banc d'essai qui parlerait UCI avec mes propres conventions
confirmerait seulement que je suis coherent avec moi-meme. python-chess est la bibliotheque
qui fait tourner les bots de Lichess ; elle est stricte, elle attend le protocole tel qu'il est
specifie, et elle se bloque ou leve une exception quand un moteur s'en ecarte — ce qui est
exactement le retour qu'on cherche.

Ce qui est verifie :
  1. la poignee de main (id, options, uciok) ;
  2. un coup legal rendu sur la position initiale ;
  3. un mat en un trouve, et annonce « mate 1 » et non en centipions ;
  4. les lignes info : profondeur croissante, nœuds croissants ;
  5. une partie complete du moteur contre lui-meme : aucune desynchronisation ;
  6. « go infinite » puis « stop » : la reponse arrive, et vite ;
  7. l'option Hash ;
  8. les positions FEN avec roque, prise en passant et promotion ;
  9. une position sans coup legal : il faut quand meme repondre ;
 10. les entrees malformees : ni plantage, ni blocage.
"""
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

CHEMIN = sys.argv[1] if len(sys.argv) > 1 else "./echecs-uci"
echecs = 0


def verifier(condition, quoi, detail=""):
    global echecs
    print(f"  {'ok  ' if condition else 'ECHEC'} {quoi}")
    if not condition:
        if detail:
            print(f"        {detail}")
        echecs += 1


def ouvrir():
    return chess.engine.SimpleEngine.popen_uci(CHEMIN, timeout=20)


def essai_poignee_de_main():
    with ouvrir() as moteur:
        verifier("Echecs" in moteur.id.get("name", ""), "le moteur s'identifie",
                 f"id = {moteur.id}")
        verifier(moteur.id.get("author", "") != "", "l'auteur est annonce")
        verifier("Hash" in moteur.options, "l'option Hash est declaree",
                 f"options = {list(moteur.options)}")
        if "Hash" in moteur.options:
            h = moteur.options["Hash"]
            verifier(h.type == "spin" and h.default == 64,
                     "Hash est un entier de defaut 64", f"{h.type}, defaut {h.default}")


def essai_coup_initial():
    with ouvrir() as moteur:
        plateau = chess.Board()
        resultat = moteur.play(plateau, chess.engine.Limit(time=0.3))
        verifier(resultat.move is not None and resultat.move in plateau.legal_moves,
                 "coup legal sur la position initiale", f"coup = {resultat.move}")


def essai_mat_en_un():
    with ouvrir() as moteur:
        # Mat du berger a jouer : les Blancs jouent Dxf7#.
        plateau = chess.Board("r1bqkbnr/pppp1ppp/2n5/4p3/2B1P3/5Q2/PPPP1PPP/RNB1K1NR w - - 0 1")
        resultat = moteur.play(plateau, chess.engine.Limit(time=1.0))
        verifier(resultat.move == chess.Move.from_uci("f3f7"),
                 "le mat en un est trouve", f"coup = {resultat.move}")

        info = moteur.analyse(plateau, chess.engine.Limit(time=1.0))
        score = info["score"].white()
        verifier(score.is_mate() and score.mate() == 1,
                 "le score est annonce « mate 1 », pas en centipions", f"score = {score}")


def essai_lignes_info():
    with ouvrir() as moteur:
        plateau = chess.Board()
        with moteur.analysis(plateau, chess.engine.Limit(depth=8)) as analyse:
            profondeurs, noeuds = [], []
            for info in analyse:
                if "depth" in info:
                    profondeurs.append(info["depth"])
                if "nodes" in info:
                    noeuds.append(info["nodes"])
        verifier(len(profondeurs) >= 5, "plusieurs lignes info sont emises",
                 f"profondeurs = {profondeurs}")
        verifier(profondeurs == sorted(profondeurs), "la profondeur ne recule jamais",
                 f"profondeurs = {profondeurs}")
        verifier(len(noeuds) >= 2 and noeuds == sorted(noeuds),
                 "le compte de nœuds ne recule jamais", f"noeuds = {noeuds}")
        verifier(max(profondeurs, default=0) <= 8,
                 "la profondeur demandee est respectee", f"max = {max(profondeurs, default=0)}")


def essai_partie_complete():
    with ouvrir() as moteur:
        plateau = chess.Board()
        coups = 0
        while not plateau.is_game_over(claim_draw=True) and coups < 40:
            resultat = moteur.play(plateau, chess.engine.Limit(time=0.1))
            if resultat.move is None:
                verifier(False, "coup rendu a chaque tour", f"aucun coup au coup {coups}")
                return
            if resultat.move not in plateau.legal_moves:
                verifier(False, "tous les coups joues sont legaux",
                         f"coup illegal {resultat.move} sur {plateau.fen()}")
                return
            plateau.push(resultat.move)
            coups += 1
        verifier(coups >= 20, f"partie contre lui-meme : {coups} coups sans desynchronisation")
        verifier(plateau.is_valid(), "la position finale est valide", plateau.fen())


def essai_stop():
    with ouvrir() as moteur:
        plateau = chess.Board()
        depart = time.monotonic()
        with moteur.analysis(plateau) as analyse:        # sans limite : « go infinite »
            time.sleep(0.6)
            analyse.stop()
            coup = analyse.wait().move
        ecoule = time.monotonic() - depart
        verifier(coup is not None, "« stop » rend un coup", f"coup = {coup}")
        verifier(ecoule < 5.0, f"« stop » repond vite ({ecoule:.1f} s)")


def essai_option_hash():
    with ouvrir() as moteur:
        moteur.configure({"Hash": 16})
        resultat = moteur.play(chess.Board(), chess.engine.Limit(time=0.2))
        verifier(resultat.move is not None, "le moteur joue encore avec Hash = 16")
        moteur.configure({"Hash": 256})
        resultat = moteur.play(chess.Board(), chess.engine.Limit(time=0.2))
        verifier(resultat.move is not None, "le moteur joue encore avec Hash = 256")


def essai_positions_particulieres():
    with ouvrir() as moteur:
        cas = [
            ("roque disponible",   "r3k2r/pppppppp/8/8/8/8/PPPPPPPP/R3K2R w KQkq - 0 1"),
            ("prise en passant",   "rnbqkbnr/ppp1p1pp/8/3pPp2/8/8/PPPP1PPP/RNBQKBNR w KQkq f6 0 4"),
            ("promotion imminente", "8/P6k/8/8/8/8/6K1/8 w - - 0 1"),
            ("finale depouillee",  "8/8/4k3/8/8/4K3/8/7R w - - 0 1"),
        ]
        for quoi, fen in cas:
            plateau = chess.Board(fen)
            resultat = moteur.play(plateau, chess.engine.Limit(time=0.3))
            verifier(resultat.move is not None and resultat.move in plateau.legal_moves,
                     f"{quoi} : coup legal", f"{resultat.move} sur {fen}")

        # Une suite de coups envoyee en « position ... moves », promotion comprise : c'est le
        # chemin ou une erreur d'analyse du coup desynchroniserait tout.
        plateau = chess.Board("8/P6k/8/8/8/8/6K1/8 w - - 0 1")
        plateau.push(chess.Move.from_uci("a7a8q"))
        resultat = moteur.play(plateau, chess.engine.Limit(time=0.3))
        verifier(resultat.move is not None and resultat.move in plateau.legal_moves,
                 "une promotion rejouee depuis l'historique est acceptee",
                 f"{resultat.move} sur {plateau.fen()}")


def essai_sans_coup_legal():
    """Une position de mat. python-chess refuse d'appeler play() sur une partie finie, donc on
    parle le protocole a la main : le moteur doit repondre « bestmove 0000 » et non se taire.
    Un moteur muet bloque l'interface indefiniment."""
    import subprocess
    for quoi, fen in [("mat", "rnb1kbnr/pppp1ppp/8/4p3/6Pq/5P2/PPPPP2P/RNBQKBNR w KQkq - 1 3"),
                      ("pat", "7k/5Q2/6K1/8/8/8/8/8 b - - 0 1")]:
        entree = f"uci\nisready\nposition fen {fen}\ngo movetime 200\nquit\n"
        p = subprocess.run([CHEMIN], input=entree, capture_output=True, text=True, timeout=20)
        verifier("bestmove" in p.stdout, f"position de {quoi} : un bestmove est quand meme emis",
                 p.stdout[-200:])
        verifier(p.stdout.count("bestmove") == 1,
                 f"position de {quoi} : exactement un bestmove",
                 f"{p.stdout.count('bestmove')} occurrences")


def essai_entrees_malformees():
    """UCI impose d'ignorer ce qu'on ne comprend pas. Le moteur ne doit ni planter ni se
    bloquer, et doit rester utilisable ensuite."""
    import subprocess
    entree = "\n".join([
        "",                                  # ligne vide
        "commande_inconnue avec des mots",
        "position",                          # tronquee
        "position fen pas-une-fen",
        "position startpos moves z9z9",      # coup illegal
        "go depth",                          # argument manquant
        "setoption name Inconnue value 1",
        "setoption name Hash value 99999",   # hors bornes
        "uci", "isready",
        "position startpos",
        "go movetime 200",
        "quit",
    ]) + "\n"
    p = subprocess.run([CHEMIN], input=entree, capture_output=True, text=True, timeout=30)
    verifier(p.returncode == 0, "sortie propre malgre les entrees malformees",
             f"code = {p.returncode}")
    verifier("uciok" in p.stdout, "le moteur repond encore apres les entrees malformees")
    verifier("bestmove" in p.stdout, "et joue encore un coup")


def main():
    print("\n== ADAPTATEUR UCI (pilote par python-chess) ==")
    for nom, fonction in [
        ("poignee de main",        essai_poignee_de_main),
        ("coup initial",           essai_coup_initial),
        ("mat en un",              essai_mat_en_un),
        ("lignes info",            essai_lignes_info),
        ("option Hash",            essai_option_hash),
        ("positions particulieres", essai_positions_particulieres),
        ("arret sur stop",         essai_stop),
        ("sans coup legal",        essai_sans_coup_legal),
        ("entrees malformees",     essai_entrees_malformees),
        ("partie complete",        essai_partie_complete),
    ]:
        print(f"\n-- {nom} --")
        try:
            fonction()
        except Exception as e:                                    # noqa: BLE001
            global echecs
            echecs += 1
            print(f"  ECHEC exception : {type(e).__name__}: {e}")

    print(f"\n{'ADAPTATEUR UCI : OK' if echecs == 0 else 'ADAPTATEUR UCI : ECHEC'} "
          f"({echecs} echec(s))")
    return 0 if echecs == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
