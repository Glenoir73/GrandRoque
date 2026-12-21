// SPDX-License-Identifier: GPL-3.0-or-later
//! Entrées « menaces » (essai du 20 décembre 2026) : en plus des entrées pièce × case à seaux de
//! roi (ChessBucketsMirrored, 768 × 8), chaque pièce autre qu'un roi active une entrée
//! « pièce × case × état », l'état résumant qui l'attaque et qui la défend :
//!
//! - plus petit attaquant adverse : 0 aucun, 1 pion, 2 cavalier ou fou, 3 tour, 4 dame ou roi ;
//! - meilleur défenseur de son camp : 0 aucun, 1 pion, 2 autre pièce (roi compris) ;
//! - rapport de forces : 0 moins d'attaquants que de défenseurs, 1 autant, 2 plus.
//!
//! état = (attaquant × 3 + défenseur) × 3 + rapport, soit 45 états. Attaques directes seulement
//! (pas de rayons X), avec l'occupation réelle ; une pièce clouée à son roi n'attaque et ne défend
//! que le long de la ligne du clouage. Entrée = 768 × (8 + état) + indice Chess768 de la pièce,
//! avec la même symétrie horizontale que le seau de roi du camp. Une pièce clouée active en plus
//! l'entrée 768 × (8 + 45) + indice (bloc « clouée », additif). Le calcul C++ identique est dans
//! nnue/menaces.h (vérifié par nnue/verifier_menaces.sh).

use bullet::game::{
    formats::bulletformat::ChessBoard,
    inputs::{ChessBucketsMirrored, SparseInputType},
};

/// Nombre d'états par pièce.
pub const ETATS: usize = 45;
/// Blocs de 768 entrées après les seaux de roi : 45 états puis le bloc « clouée ».
pub const BLOCS_MENACES: usize = ETATS + 1;

/// Seaux de roi + menaces.
#[derive(Clone, Copy, Debug)]
pub struct ChessMenaces {
    roi: ChessBucketsMirrored,
    seaux_roi: usize,
}

impl ChessMenaces {
    pub fn new(disposition: [usize; 32], seaux_roi: usize) -> Self {
        Self { roi: ChessBucketsMirrored::new(disposition), seaux_roi }
    }
}

const NORD: [i32; 4] = [8, -8, 1, -1];
const DIAG: [i32; 4] = [9, 7, -7, -9];

/// Cases attaquées par une pièce glissante depuis `sq`, arrêtée par la première pièce rencontrée.
fn rayons(sq: usize, occ: u64, dirs: &[i32; 4]) -> u64 {
    let mut a = 0u64;
    for &d in dirs {
        let mut s = sq as i32;
        loop {
            let col = s % 8;
            let n = s + d;
            if !(0..64).contains(&n) {
                break;
            }
            // Pas de passage d'un bord à l'autre de l'échiquier
            if (d == 1 || d == 9 || d == -7) && col == 7 {
                break;
            }
            if (d == -1 || d == 7 || d == -9) && col == 0 {
                break;
            }
            a |= 1u64 << n;
            if occ & (1u64 << n) != 0 {
                break;
            }
            s = n;
        }
    }
    a
}

fn sauts(sq: usize, deltas: &[(i32, i32)]) -> u64 {
    let (r, c) = ((sq / 8) as i32, (sq % 8) as i32);
    let mut a = 0u64;
    for &(dr, dc) in deltas {
        let (nr, nc) = (r + dr, c + dc);
        if (0..8).contains(&nr) && (0..8).contains(&nc) {
            a |= 1u64 << (nr * 8 + nc);
        }
    }
    a
}

const CAVALIER: [(i32, i32); 8] = [(1, 2), (2, 1), (2, -1), (1, -2), (-1, -2), (-2, -1), (-2, 1), (-1, 2)];
const ROI: [(i32, i32); 8] = [(1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1), (0, -1), (1, -1)];

/// Cases attaquées par une pièce `type` (0 pion … 5 roi) de couleur `c` (0 = pions vers le haut).
pub fn attaques(type_: usize, c: usize, sq: usize, occ: u64) -> u64 {
    match type_ {
        0 => sauts(sq, if c == 0 { &[(1, -1), (1, 1)] } else { &[(-1, -1), (-1, 1)] }),
        1 => sauts(sq, &CAVALIER),
        2 => rayons(sq, occ, &DIAG),
        3 => rayons(sq, occ, &NORD),
        4 => rayons(sq, occ, &DIAG) | rayons(sq, occ, &NORD),
        _ => sauts(sq, &ROI),
    }
}

/// Classe d'attaquant : 1 pion, 2 cavalier ou fou, 3 tour, 4 dame ou roi.
const CLASSE: [u8; 6] = [1, 2, 2, 3, 4, 4];

const DIRECTIONS: [(i32, i32); 8] = [(1, 0), (-1, 0), (0, 1), (0, -1), (1, 1), (1, -1), (-1, 1), (-1, -1)];

/// Lignes de clouage : pour chaque case, les cases où sa pièce peut encore agir (toutes si elle
/// n'est pas clouée ; sinon de la case voisine du roi jusqu'à la pièce qui cloue, incluse).
fn lignes_clouage(piece: &[Option<(usize, usize)>; 64]) -> [u64; 64] {
    let mut ligne = [u64::MAX; 64];
    for c in 0..2 {
        let Some(k) = (0..64).find(|&s| piece[s] == Some((c, 5))) else { continue };
        for (i, &(dr, dc)) in DIRECTIONS.iter().enumerate() {
            let diagonale = i >= 4;
            let (mut r, mut col) = ((k / 8) as i32, (k % 8) as i32);
            let mut masque = 0u64;
            let mut bloqueur: Option<usize> = None;
            loop {
                r += dr;
                col += dc;
                if !(0..8).contains(&r) || !(0..8).contains(&col) {
                    break;
                }
                let s = (r * 8 + col) as usize;
                masque |= 1u64 << s;
                let Some((pc, pt)) = piece[s] else { continue };
                match bloqueur {
                    None if pc == c => bloqueur = Some(s),
                    None => break,
                    Some(b) => {
                        let glisse = pt == 4 || (diagonale && pt == 2) || (!diagonale && pt == 3);
                        if pc != c && glisse {
                            ligne[b] = masque;
                        }
                        break;
                    }
                }
            }
        }
    }
    ligne
}

/// Pour chaque pièce autre qu'un roi : (couleur, type, case, état, clouée). Couleur 0 = camp au
/// trait dans ChessBoard (échiquier vu de son côté, ses pions montent).
pub fn etats(pos: &ChessBoard) -> Vec<(usize, usize, usize, usize, bool)> {
    let occ = pos.occ();
    let pieces: Vec<(usize, usize, usize)> =
        pos.into_iter().map(|(p, sq)| (usize::from(p & 8 > 0), usize::from(p & 7), usize::from(sq))).collect();
    let mut sur = [None; 64];
    for &(c, t, sq) in &pieces {
        sur[sq] = Some((c, t));
    }
    let ligne = lignes_clouage(&sur);
    let mut nombre = [[0u8; 64]; 2];
    let mut classe = [[9u8; 64]; 2];
    for &(c, t, sq) in &pieces {
        let mut a = attaques(t, c, sq, occ) & ligne[sq];
        while a != 0 {
            let s = a.trailing_zeros() as usize;
            a &= a - 1;
            nombre[c][s] += 1;
            classe[c][s] = classe[c][s].min(CLASSE[t]);
        }
    }
    let mut v = Vec::with_capacity(32);
    for &(c, t, sq) in &pieces {
        if t == 5 {
            continue;
        }
        let e = 1 - c;
        let (na, nd) = (nombre[e][sq], nombre[c][sq]);
        let att = if na > 0 { usize::from(classe[e][sq]) } else { 0 };
        let def = if nd == 0 { 0 } else if classe[c][sq] == 1 { 1 } else { 2 };
        let rap = if na < nd { 0 } else if na == nd { 1 } else { 2 };
        v.push((c, t, sq, (att * 3 + def) * 3 + rap, ligne[sq] != u64::MAX));
    }
    v
}

impl SparseInputType for ChessMenaces {
    type RequiredDataType = ChessBoard;

    fn num_inputs(&self) -> usize {
        768 * (self.seaux_roi + BLOCS_MENACES)
    }

    fn max_active(&self) -> usize {
        80
    }

    fn map_features<F: FnMut(usize, usize)>(&self, pos: &Self::RequiredDataType, mut f: F) {
        self.roi.map_features(pos, &mut f);
        let sym = |ksq: u8| if ksq % 8 > 3 { 7 } else { 0 };
        let (stm_sym, ntm_sym) = (sym(pos.our_ksq()), sym(pos.opp_ksq()));
        for (c, t, sq, etat, clouee) in etats(pos) {
            let stm = ([0, 384][c] + 64 * t + sq) ^ stm_sym;
            let ntm = ([384, 0][c] + 64 * t + (sq ^ 56)) ^ ntm_sym;
            let base = 768 * (self.seaux_roi + etat);
            f(base + stm, base + ntm);
            if clouee {
                let base = 768 * (self.seaux_roi + ETATS);
                f(base + stm, base + ntm);
            }
        }
    }

    fn shorthand(&self) -> String {
        format!("768x{}hm+m{}c", self.seaux_roi, ETATS)
    }

    fn description(&self) -> String {
        "Entrées à seaux de roi et menaces par pièce".to_string()
    }
}
