// SPDX-License-Identifier: GPL-3.0-or-later
//! binpack - Outil pour les binpacks de Stockfish (données de Leela, voir nnue/README.md).
//!
//!     binpack compter <fichier.binpack>
//!         nombre de positions, et combien passent le filtre de l'entraînement
//!     binpack texte <fichier.binpack> <nombre> [pas]
//!         écrit sur la sortie <nombre> positions filtrées (une sur [pas], 1000 par défaut) au
//!         format texte de gen_donnees.py : pour calibrer l'échelle (calibrer_echelle.py) et
//!         faire un jeu de validation (valider.sh)
//!     binpack harmoniser <fichier.binpack> <courbe_leela.txt> <sortie.txt> [nombre] [pas]
//!         écrit au format texte de gen_donnees.py les positions filtrées (au plus [nombre], une
//!         sur [pas], 1 par défaut), notes converties à l'échelle de Stockfish par la courbe de
//!         calibrer_leela.py (par seau de matériel, interpolation linéaire). Le fichier se
//!         prépare ensuite comme nos données (preparer_donnees.sh).
//!     binpack harmoniser-bullet <entree.data> <courbe.txt> <sortie.data>
//!         même conversion des notes, mais pour des données déjà au format de bullet (ChessBoard,
//!         32 octets : note i16 aux octets 24-25, du point de vue du camp au trait) ; seau de
//!         matériel d'après l'occupation (octets 0-7). Fichiers non compressés (zstd -d avant).
//!     (<ref.data> : un ou plusieurs fichiers séparés par des virgules, a.data,b.data)
//!     binpack hors-ref <ref.data> <fichier.data> <nombre> <sortie.data>
//!         écrit les <nombre> premières positions de <fichier.data> ABSENTES de <ref.data> (même
//!         enregistrement de 32 octets), et la part des positions présentes. Sert à isoler les
//!         positions Leela de complet.data / grand.data (ref = melange.data, nos données) pour
//!         mesurer leur échelle seules.
//!     binpack corriger-hors-ref <ref.data> <courbe.txt> <fichier.data>
//!         corrige SUR PLACE, par la courbe, la note des positions de <fichier.data> absentes de
//!         <ref.data> ; les nôtres restent intactes. Aucune place disque en plus. Reprise
//!         automatique : la progression est notée dans <fichier.data>.progres (relancer la même
//!         commande après une interruption ; ne jamais la relancer une fois finie : la
//!         correction s'appliquerait deux fois — le programme refuse si .progres dit « fini »).
//!         Mémoire : 8 octets par position de <ref.data> (melange.data, 800 M : 6,4 Go).
//!     binpack creer-test <entree.txt> <sortie.binpack>
//!         (développement) binpack de test à partir de lignes « FEN | note | résultat | coup »
//!
//! Les fichiers téléchargés sont compressés (.binpack.zst) : les décompresser d'abord
//! (zstd -d fichier.binpack.zst).

use std::{
    fs::File,
    io::{BufRead, BufReader, BufWriter, Write},
};

use entrainement::{garder, ligne_texte};
use sfbinpack::{
    CompressedTrainingDataEntryReader, CompressedTrainingDataEntryWriter, TrainingDataEntry,
    chess::{
        coords::Square,
        piece::Piece,
        position::Position,
        r#move::{Move, MoveType},
    },
};

fn lecteur(chemin: &str) -> CompressedTrainingDataEntryReader<File> {
    let f = File::open(chemin).unwrap_or_else(|e| panic!("impossible d'ouvrir {chemin} : {e}"));
    CompressedTrainingDataEntryReader::new(f).unwrap_or_else(|e| panic!("{chemin} n'est pas un binpack lisible : {e:?}"))
}

fn case(nom: &str) -> Square {
    let b = nom.as_bytes();
    Square::new(((b[1] - b'1') * 8 + (b[0] - b'a')) as u32)
}

/// Courbe de calibrer_leela.py : par seau de matériel, points (note Leela, note Stockfish).
fn lire_courbe(chemin: &str) -> Vec<Vec<(f64, f64)>> {
    let mut c = vec![Vec::new(); 8];
    for l in BufReader::new(File::open(chemin).unwrap_or_else(|e| panic!("{chemin} : {e}"))).lines() {
        let l = l.unwrap();
        if l.starts_with('#') || l.trim().is_empty() {
            continue;
        }
        let v: Vec<f64> = l.split_whitespace().map(|x| x.parse().expect("courbe : nombre attendu")).collect();
        c[v[0] as usize].push((v[1], v[2]));
    }
    for (b, pts) in c.iter().enumerate() {
        assert!(pts.len() >= 2, "courbe : seau {b} incomplet");
    }
    c
}

fn appliquer(pts: &[(f64, f64)], x: f64) -> f64 {
    // Hors des points mesurés : pente 1 (comme calibrer_leela.py)
    let (premier, dernier) = (pts[0], pts[pts.len() - 1]);
    if x <= premier.0 {
        return premier.1 + (x - premier.0);
    }
    if x >= dernier.0 {
        return dernier.1 + (x - dernier.0);
    }
    let i = pts.partition_point(|p| p.0 < x).clamp(1, pts.len() - 1);
    let ((x0, y0), (x1, y1)) = (pts[i - 1], pts[i]);
    y0 + (y1 - y0) * (x - x0) / (x1 - x0)
}

/// Empreinte 64 bits d'un enregistrement bullet de 32 octets.
fn empreinte(r: &[u8]) -> u64 {
    let mut h = 0x9E37_79B9_7F4A_7C15u64;
    for k in 0..4 {
        let x = u64::from_le_bytes(r[8 * k..8 * k + 8].try_into().unwrap());
        h = (h ^ x).wrapping_mul(0xBF58_476D_1CE4_E5B9);
        h ^= h >> 31;
    }
    h ^ (h >> 29)
}

/// Lit un fichier par blocs d'enregistrements de 32 octets ; s'arrête quand `f` renvoie false.
fn par_blocs(chemin: &str, mut f: impl FnMut(&[u8]) -> bool) {
    use std::io::Read;
    let mut entree = BufReader::with_capacity(1 << 24, File::open(chemin).unwrap_or_else(|e| panic!("{chemin} : {e}")));
    let mut tampon = vec![0u8; 32 * 65536];
    loop {
        let mut lu = 0;
        while lu < tampon.len() {
            let n = entree.read(&mut tampon[lu..]).unwrap();
            if n == 0 {
                break;
            }
            lu += n;
        }
        if !f(&tampon[..lu / 32 * 32]) || lu < tampon.len() {
            break;
        }
    }
}

/// Ensemble des empreintes d'un fichier de référence : tableau trié + index sur les 24 bits de
/// poids fort (recherche en ~2 accès mémoire).
struct Reference {
    v: Vec<u64>,
    index: Vec<u32>,
}

impl Reference {
    /// `chemins` : un ou plusieurs fichiers séparés par des virgules (a.data,b.data).
    fn charger(chemins: &str) -> Reference {
        let liste: Vec<&str> = chemins.split(',').collect();
        let taille: u64 = liste.iter()
            .map(|c| std::fs::metadata(c).unwrap_or_else(|e| panic!("{c} : {e}")).len() / 32).sum();
        eprintln!("référence {chemins} : {taille} positions, {:.1} Go de mémoire…", taille as f64 * 8.0 / 1e9);
        let mut v = Vec::with_capacity(taille as usize);
        for c in liste {
            par_blocs(c, |b| {
                v.extend(b.chunks_exact(32).map(empreinte));
                true
            });
        }
        v.sort_unstable();
        v.dedup();
        assert!(v.len() < u32::MAX as usize, "référence trop grande pour l'index");
        let mut index = vec![0u32; (1 << 24) + 1];
        let mut j = 0usize;
        for (k, case) in index.iter_mut().enumerate() {
            while j < v.len() && ((v[j] >> 40) as usize) < k {
                j += 1;
            }
            *case = j as u32;
        }
        eprintln!("référence prête : {} empreintes distinctes", v.len());
        Reference { v, index }
    }

    fn contient(&self, h: u64) -> bool {
        let k = (h >> 40) as usize;
        self.v[self.index[k] as usize..self.index[k + 1] as usize].binary_search(&h).is_ok()
    }
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    match args.get(1).map(String::as_str) {
        Some("compter") if args.len() == 3 => {
            let mut r = lecteur(&args[2]);
            let (mut total, mut gardees) = (0u64, 0u64);
            while r.has_next() {
                let e = r.next();
                total += 1;
                if garder(&e) {
                    gardees += 1;
                }
                if total % 100_000_000 == 0 {
                    eprintln!("  {total} positions lues…");
                }
            }
            println!("{total} positions, dont {gardees} gardées par le filtre ({:.0} %)", 100.0 * gardees as f64 / total.max(1) as f64);
        }
        Some("texte") if args.len() >= 4 => {
            let nombre: u64 = args[3].parse().expect("nombre");
            let pas: u64 = args.get(4).and_then(|s| s.parse().ok()).unwrap_or(1000).max(1);
            let mut r = lecteur(&args[2]);
            let mut sortie = BufWriter::new(std::io::stdout().lock());
            let (mut vues, mut ecrites) = (0u64, 0u64);
            while r.has_next() && ecrites < nombre {
                let e = r.next();
                if !garder(&e) {
                    continue;
                }
                vues += 1;
                if vues % pas == 0 {
                    if let Some(l) = ligne_texte(&e) {
                        writeln!(sortie, "{l}").unwrap();
                        ecrites += 1;
                    }
                }
            }
            eprintln!("{ecrites} positions écrites");
        }
        Some("harmoniser") if args.len() >= 5 => {
            let courbe = lire_courbe(&args[3]);
            let nombre: u64 = args.get(5).and_then(|s| s.parse().ok()).unwrap_or(u64::MAX);
            let pas: u64 = args.get(6).and_then(|s| s.parse().ok()).unwrap_or(1).max(1);
            let mut r = lecteur(&args[2]);
            let mut sortie = BufWriter::new(File::create(&args[4]).expect("sortie"));
            let (mut vues, mut ecrites) = (0u64, 0u64);
            while r.has_next() && ecrites < nombre {
                let e = r.next();
                if !garder(&e) {
                    continue;
                }
                vues += 1;
                if vues % pas != 0 {
                    continue;
                }
                let Some(l) = ligne_texte(&e) else { continue };
                let p: Vec<&str> = l.split(" | ").collect();
                let pieces = p[0].split(' ').next().unwrap().chars().filter(|c| c.is_ascii_alphabetic()).count();
                let seau = ((pieces.max(2) - 2) / 4).min(7);
                let leela: f64 = p[1].parse().unwrap();
                let note = appliquer(&courbe[seau], leela.clamp(-3000.0, 3000.0)).round().clamp(-10000.0, 10000.0) as i32;
                writeln!(sortie, "{} | {} | {}", p[0], note, p[2]).unwrap();
                ecrites += 1;
                if ecrites % 50_000_000 == 0 {
                    eprintln!("  {ecrites} positions écrites…");
                }
            }
            sortie.flush().unwrap();
            eprintln!("{ecrites} positions écrites dans {}", args[4]);
        }
        Some("harmoniser-bullet") if args.len() == 5 => {
            use std::io::Read;
            let courbe = lire_courbe(&args[3]);
            let mut entree = BufReader::with_capacity(1 << 24, File::open(&args[2]).expect("entrée"));
            let mut sortie = BufWriter::with_capacity(1 << 24, File::create(&args[4]).expect("sortie"));
            let mut tampon = vec![0u8; 32 * 65536];
            let mut total = 0u64;
            loop {
                let mut lu = 0;
                while lu < tampon.len() {
                    let n = entree.read(&mut tampon[lu..]).unwrap();
                    if n == 0 {
                        break;
                    }
                    lu += n;
                }
                let complets = lu / 32 * 32;
                for r in tampon[..complets].chunks_exact_mut(32) {
                    let occ = u64::from_le_bytes(r[0..8].try_into().unwrap());
                    let seau = ((occ.count_ones().max(2) as usize - 2) / 4).min(7);
                    let note = i16::from_le_bytes([r[24], r[25]]) as f64;
                    let h = appliquer(&courbe[seau], note).round().clamp(-32000.0, 32000.0) as i16;
                    r[24..26].copy_from_slice(&h.to_le_bytes());
                }
                sortie.write_all(&tampon[..complets]).unwrap();
                total += (complets / 32) as u64;
                if lu < tampon.len() {
                    break;
                }
            }
            sortie.flush().unwrap();
            eprintln!("{total} positions converties dans {}", args[4]);
        }
        Some("hors-ref") if args.len() == 6 => {
            let reference = Reference::charger(&args[2]);
            let nombre: u64 = args[4].parse().expect("nombre");
            let mut sortie = BufWriter::new(File::create(&args[5]).expect("sortie"));
            let (mut vues, mut presentes, mut ecrites) = (0u64, 0u64, 0u64);
            // On parcourt tout le fichier pour la part, mais on n'écrit que <nombre> positions ;
            // on s'arrête après au plus 20 × <nombre> positions lues (échantillon suffisant).
            let limite = nombre.saturating_mul(20);
            par_blocs(&args[3], |b| {
                for r in b.chunks_exact(32) {
                    if vues >= limite {
                        return false;
                    }
                    vues += 1;
                    if reference.contient(empreinte(r)) {
                        presentes += 1;
                    } else if ecrites < nombre {
                        sortie.write_all(r).unwrap();
                        ecrites += 1;
                    }
                }
                true
            });
            sortie.flush().unwrap();
            println!("{vues} positions lues, {presentes} présentes dans la référence ({:.2} %), {ecrites} absentes écrites dans {}",
                     100.0 * presentes as f64 / vues.max(1) as f64, args[5]);
        }
        Some("corriger-hors-ref") if args.len() == 5 => {
            use std::io::{Read, Seek, SeekFrom};
            let chemin = &args[4];
            let progres = format!("{chemin}.progres");
            let debut: u64 = match std::fs::read_to_string(&progres) {
                Ok(t) if t.trim() == "fini" => {
                    eprintln!("{progres} dit « fini » : correction déjà appliquée, rien à faire (supprimer {progres} seulement si le fichier a été restauré)");
                    std::process::exit(1);
                }
                Ok(t) => t.trim().parse().expect("progression illisible"),
                Err(_) => 0,
            };
            let courbe = lire_courbe(&args[3]);
            let reference = Reference::charger(&args[2]);
            let mut f = std::fs::OpenOptions::new().read(true).write(true).open(chemin).expect("fichier");
            let taille = f.metadata().unwrap().len() / 32 * 32;
            // Journal : copie ORIGINALE du bloc en cours d'écriture (8 octets de position + les
            // données). Si une interruption survient entre l'écriture du bloc et la mise à jour de
            // la progression, le bloc est restauré depuis le journal avant de reprendre : aucune
            // position n'est corrigée deux fois.
            let journal = format!("{chemin}.journal");
            if let Ok(j) = std::fs::read(&journal) {
                if j.len() >= 8 {
                    let jpos = u64::from_le_bytes(j[0..8].try_into().unwrap());
                    if jpos == debut && j.len() > 8 {
                        f.seek(SeekFrom::Start(jpos)).unwrap();
                        f.write_all(&j[8..]).unwrap();
                        f.sync_data().unwrap();
                        eprintln!("bloc à l'octet {jpos} restauré depuis {journal}");
                    }
                }
            }
            let mut tampon = vec![0u8; 32 * (1 << 20)];
            let mut pos = debut;
            let (mut corrigees, mut gardees) = (0u64, 0u64);
            if debut > 0 {
                eprintln!("reprise à l'octet {debut} ({:.1} %)", 100.0 * debut as f64 / taille as f64);
            }
            let t0 = std::time::Instant::now();
            while pos < taille {
                let n = ((taille - pos) as usize).min(tampon.len());
                f.seek(SeekFrom::Start(pos)).unwrap();
                f.read_exact(&mut tampon[..n]).unwrap();
                {
                    let mut j = File::create(&journal).unwrap();
                    j.write_all(&pos.to_le_bytes()).unwrap();
                    j.write_all(&tampon[..n]).unwrap();
                    j.sync_data().unwrap();
                }
                for r in tampon[..n].chunks_exact_mut(32) {
                    if reference.contient(empreinte(r)) {
                        gardees += 1;
                        continue;
                    }
                    let occ = u64::from_le_bytes(r[0..8].try_into().unwrap());
                    let seau = ((occ.count_ones().max(2) as usize - 2) / 4).min(7);
                    let note = i16::from_le_bytes([r[24], r[25]]) as f64;
                    let h = appliquer(&courbe[seau], note).round().clamp(-32000.0, 32000.0) as i16;
                    r[24..26].copy_from_slice(&h.to_le_bytes());
                    corrigees += 1;
                }
                f.seek(SeekFrom::Start(pos)).unwrap();
                f.write_all(&tampon[..n]).unwrap();
                f.sync_data().unwrap();
                pos += n as u64;
                std::fs::write(&progres, pos.to_string()).unwrap();
                if (pos / tampon.len() as u64) % 64 == 0 || pos == taille {
                    let ecoule = t0.elapsed().as_secs_f64();
                    let fait = (pos - debut) as f64;
                    eprintln!("  {:.1} % ({corrigees} corrigées, {gardees} gardées), reste ≈ {:.0} min",
                              100.0 * pos as f64 / taille as f64, (taille - pos) as f64 * ecoule / fait.max(1.0) / 60.0);
                }
            }
            std::fs::write(&progres, "fini").unwrap();
            let _ = std::fs::remove_file(&journal);
            println!("terminé : {corrigees} positions corrigées, {gardees} gardées intactes (présentes dans la référence)");
        }
        Some("creer-test") if args.len() == 4 => {
            let entree = BufReader::new(File::open(&args[2]).expect("entrée"));
            let mut w = CompressedTrainingDataEntryWriter::new(File::create(&args[3]).expect("sortie")).expect("écriture");
            let mut n = 0;
            for ligne in entree.lines() {
                let ligne = ligne.unwrap();
                let p: Vec<&str> = ligne.split(" | ").collect();
                if p.len() != 4 {
                    continue;
                }
                let pos = Position::from_fen(p[0]).expect("FEN");
                let blancs = pos.side_to_move().ordinal() == 0;
                let note: i32 = p[1].parse().unwrap();
                let res = match p[2] { "1.0" => 1, "0.5" => 0, _ => -1 };
                let mv = Move::new(case(&p[3][0..2]), case(&p[3][2..4]), MoveType::Normal, Piece::none());
                let ply: u16 = 2 * p[0].split(' ').nth(5).and_then(|s| s.parse().ok()).unwrap_or(1u16) - if blancs { 2 } else { 1 };
                let e = TrainingDataEntry {
                    pos,
                    mv,
                    score: if blancs { note } else { -note } as i16,
                    ply,
                    result: if blancs { res } else { -res },
                };
                w.write_entry(&e).expect("écriture");
                n += 1;
            }
            w.flush_and_end();
            eprintln!("{n} positions écrites");
        }
        _ => {
            eprintln!("usage : binpack compter <f.binpack> | texte <f.binpack> <nombre> [pas] | harmoniser <f.binpack> <courbe.txt> <sortie.txt> [nombre] [pas] | harmoniser-bullet <entree.data> <courbe.txt> <sortie.data> | hors-ref <ref.data> <fichier.data> <nombre> <sortie.data> | corriger-hors-ref <ref.data> <courbe.txt> <fichier.data> | creer-test <entree.txt> <sortie.binpack>");
            std::process::exit(2);
        }
    }
}
