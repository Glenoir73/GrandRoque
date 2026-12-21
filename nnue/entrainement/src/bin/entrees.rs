// SPDX-License-Identifier: GPL-3.0-or-later
//! entrees - Entrées actives de la première couche, calculées par bullet, pour comparaison avec
//! le moteur (nnue/verifier_entrees.sh).
//!
//!     entrees <768 | k4 | k8 | k8m>  < positions.txt   (k8m : seaux de roi et menaces)
//!
//! Pour chaque FEN lue (une par ligne), écrit les numéros d'entrée du camp au trait puis ceux de
//! l'autre camp, triés : « a b c … ; x y z … ».

use std::io::{BufRead, Write};

use bullet::game::{
    formats::bulletformat::ChessBoard,
    inputs::{Chess768, ChessBucketsMirrored, SparseInputType},
};
use entrainement::disposition_roi;

fn main() {
    let mode = std::env::args().nth(1).unwrap_or_else(|| "768".to_string());
    let seaux = ChessBucketsMirrored::new(disposition_roi(if mode == "k8" { 8 } else { 4 }).0);
    let mut sortie = std::io::BufWriter::new(std::io::stdout().lock());
    for ligne in std::io::stdin().lock().lines() {
        let fen = ligne.unwrap();
        let fen = fen.trim();
        if fen.is_empty() {
            continue;
        }
        let pos: ChessBoard = format!("{fen} | 0 | 0.5").parse().expect("FEN");
        let (mut stm, mut ntm) = (Vec::new(), Vec::new());
        let mut f = |a: usize, b: usize| {
            stm.push(a);
            ntm.push(b);
        };
        if mode == "k8m" {
            entrainement::menaces::ChessMenaces::new(disposition_roi(8).0, 8).map_features(&pos, &mut f)
        } else if mode != "768" { seaux.map_features(&pos, &mut f) } else { Chess768.map_features(&pos, &mut f) }
        stm.sort_unstable();
        ntm.sort_unstable();
        let txt = |v: &[usize]| v.iter().map(|x| x.to_string()).collect::<Vec<_>>().join(" ");
        writeln!(sortie, "{} ; {}", txt(&stm), txt(&ntm)).unwrap();
    }
}
