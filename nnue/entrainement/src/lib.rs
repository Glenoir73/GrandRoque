// SPDX-License-Identifier: GPL-3.0-or-later
//! Code commun à l'entraînement et à l'outil `binpack`.

use sfbinpack::{
    TrainingDataEntry,
    chess::{r#move::MoveType, piecetype::PieceType},
};

/// Positions des binpacks de Stockfish (données de Leela) gardées pour l'entraînement.
///
/// Même filtre que l'exemple de bullet et que l'entraînement de Stockfish : on écarte les
/// positions où la note ne décrit pas une position « calme », que le réseau doit juger seul,
/// la recherche (quiescence) se chargeant du reste :
/// - les 16 premiers demi-coups (ouverture jouée par un livre, peu instructive) ;
/// - le camp au trait en échec ;
/// - les notes de mat ou presque (|note| > 10 000) ;
/// - les positions dont le coup joué est une prise, une promotion, un roque ou une prise en passant.
pub fn garder(entree: &TrainingDataEntry) -> bool {
    entree.ply >= 16
        && !entree.pos.is_checked(entree.pos.side_to_move())
        && entree.score.unsigned_abs() <= 10000
        && entree.mv.mtype() == MoveType::Normal
        && entree.pos.piece_at(entree.mv.to()).piece_type() == PieceType::None
}

/// Une position au format texte des données générées (`FEN | note | résultat`), note et
/// résultat du point de vue des Blancs, comme `gen_donnees.py`.
pub fn ligne_texte(entree: &TrainingDataEntry) -> Option<String> {
    let fen = entree.pos.fen().ok()?;
    let blancs = entree.pos.side_to_move().ordinal() == 0;
    let (note, resultat) = if blancs { (entree.score as i32, entree.result) } else { (-(entree.score as i32), -entree.result) };
    let r = match resultat { 1 => "1.0", 0 => "0.5", _ => "0.0" };
    Some(format!("{fen} | {note} | {r}"))
}

/// Seaux de roi, pour le roi vu de son propre camp, sur la moitié a–d de l'échiquier (bullet
/// ramène les colonnes e–h en d–a par symétrie : g1 roqué devient b1, e1 devient d1). Doivent
/// être identiques à DISPOSITION_ROI4 / DISPOSITION_ROI8 de core/engine/nnue.cpp (vérifié par
/// core/tests/test_entrees.cpp, référence régénérée par nnue/verifier_entrees.sh).
///
/// 4 seaux (« k4 ») : rangée 1 roi roqué ou dans le coin (a–c) = 0, au centre (d) = 1 ;
/// rangée 2 = 2 ; au-delà = 3.
#[rustfmt::skip]
pub const DISPOSITION_ROI4: [usize; 32] = [
    0, 0, 0, 1,
    2, 2, 2, 2,
    3, 3, 3, 3,
    3, 3, 3, 3,
    3, 3, 3, 3,
    3, 3, 3, 3,
    3, 3, 3, 3,
    3, 3, 3, 3,
];

/// 8 seaux (« k8 ») : rangée 1 coin et petit roque (a–b) = 0, grand roque (c) = 1, centre (d) = 2 ;
/// rangée 2 côté (a–b) = 3, centre (c–d) = 4 ; rangées 3–4 = 5 ; 5–6 = 6 ; 7–8 = 7.
#[rustfmt::skip]
pub const DISPOSITION_ROI8: [usize; 32] = [
    0, 0, 1, 2,
    3, 3, 4, 4,
    5, 5, 5, 5,
    5, 5, 5, 5,
    6, 6, 6, 6,
    6, 6, 6, 6,
    7, 7, 7, 7,
    7, 7, 7, 7,
];

/// Disposition et nombre de seaux pour 4 ou 8 seaux de roi.
pub fn disposition_roi(seaux: usize) -> ([usize; 32], usize) {
    if seaux == 8 { (DISPOSITION_ROI8, 8) } else { (DISPOSITION_ROI4, 4) }
}

pub mod menaces;
