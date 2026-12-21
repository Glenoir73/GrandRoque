// SPDX-License-Identifier: GPL-3.0-or-later
//! Entraînement du réseau NNUE du moteur d'échecs avec bullet.
//!
//! Architectures (7e argument) : réseaux LINÉAIRES, les seuls que lit le moteur. Entrées
//! « pièce × case » du point de vue de chaque camp (Chess768), une couche cachée de N neurones
//! par camp (N = 256, 512, 768, 1024, 1536 ou 2048), activation SCReLU, puis une sortie unique ou
//! 8 « seaux de sortie » choisis selon le nombre de pièces (MaterialCount<8> : seau =
//! (pièces − 2) / 4, donc 0 en finale nue, 7 en début de partie).
//!     N       (768 -> N)x2 -> 1
//!     Nx8     (768 -> N)x2 -> 8 seaux
//!     Nx8k4   (768x4 -> N)x2 -> 8 seaux : 4 « seaux de roi » d'entrée (poids de la première
//!             couche choisis par la case du roi de chaque camp, avec symétrie horizontale),
//!             entraînés avec factorisation (voir plus bas)
//!     Nx8k8   (768x8 -> N)x2 -> 8 seaux : 8 seaux de roi, plus fins (voir lib.rs)
//!     Nx8k8m  (768x8 + 768x46 -> N)x2 -> 8 seaux : seaux de roi plus entrées « menaces » par
//!             pièce (src/menaces.rs ; essai du 20 décembre 2026, lu seulement par
//!             nnue/valider_menaces, pas encore par le moteur)
//! Ex. : 1024x8k8 (grand-1024k8, 13 Mo), 1536x8k8 (réseau intégré lin1536c, 19 Mo).
//! (Les architectures à couches cachées et emboîtées, h, hr, e, e2, el et c, ont été retirées le
//! 14 décembre 2026 avec leur lecture par le moteur : voir nnue/README.md.)
//! Le moteur reconnaît l'architecture d'après la taille du fichier (core/engine/nnue.cpp).
//!
//! Utilisation :
//!     cargo run -r --features rocm -- <données> [superbatches] [échelle]
//!                                     [poids du résultat] [nom] [sauvegarde] [architecture]
//!
//! Reprise : ECHECS_REPRISE=checkpoints/<nom>-<N> reprend à partir de la sauvegarde N (poids et
//! état de l'optimiseur d'AdamW) au superbatch N + 1, avec le plan donné en argument : on peut
//! prolonger un entraînement (200 → 400 superbatches ; les baisses du taux suivent le nouveau
//! total). Les positions déjà vues sont sautées. Même architecture qu'à l'origine.
//!
//! Paliers du taux d'apprentissage : ECHECS_PALIERS=340,640 divise le taux par 10 après les
//! superbatches 340 puis 640 (autant de paliers qu'on veut, en numéros absolus de superbatch).
//! Sans la variable : après 45 % puis 90 % du total, comme avant.
//!
//! <données> : notre fichier .data mélangé (preparer_donnees.sh), ou un ou plusieurs binpacks
//! de Stockfish décompressés (données de Leela), séparés par des virgules :
//!     a.binpack,b.binpack
//! Les binpacks sont lus directement, avec le filtre de positions de src/lib.rs, et mélangés
//! par paquets de 16 M de positions. Leur échelle de notes n'est pas la nôtre : la calibrer
//! (binpack texte … | calibrer_echelle.py, voir nnue/README.md).
//!
//! [sauvegarde] : un réseau est écrit toutes les N superbatches (10 par défaut). Avec 5, on peut
//! suivre l'erreur de validation au fil de l'entraînement (nnue/valider.sh).
//!
//! L'échelle se calcule avec nnue/calibrer_echelle.py sur les données (voir nnue/README.md).
//! Le moteur doit utiliser la MÊME valeur (option NnueScale, ou l'échelle intégrée).
//!
//! Le réseau quantifié est écrit dans checkpoints/<nom>-<n>/quantised.bin (format décrit
//! dans nnue/README.md, lu par core/engine/nnue.cpp).
//!
//! Vérification (développement) : ECHECS_VERIF_LOTS=20 entraîne sur 20 lots de 1024 positions
//! seulement, puis affiche la sortie du réseau non quantifié pour les positions de
//! ECHECS_VERIF_FEN (séparées par « ; »), à comparer avec l'évaluation du moteur.

use bullet::{
    game::{
        inputs::{Chess768, ChessBucketsMirrored},
        outputs::MaterialCount,
    },
    nn::{
        InitSettings, Shape,
        optimiser::{AdamW, AdamWParams},
    },
    trainer::{
        save::SavedFormat,
        schedule::{TrainingSchedule, TrainingSteps, lr, wdl},
        settings::LocalSettings,
    },
    value::{ValueTrainerBuilder, loader},
};

/// Quantification de la première couche et de la couche de sortie (lues par le moteur).
const QA: i16 = 255;
const QB: i16 = 64;
/// Nombre de seaux de sortie de l'architecture « x8 ». Le moteur suppose la même formule.
const SEAUX: usize = 8;

use entrainement::disposition_roi;

/// Entraîne puis, en mode vérification, affiche la sortie du réseau pour quelques positions.
macro_rules! entrainer {
    ($trainer:expr, $schedule:expr, $settings:expr, $donnees:expr, $echelle:expr) => {
        entrainer!($trainer, $schedule, $settings, $donnees, $echelle, |_t| {})
    };
    ($trainer:expr, $schedule:expr, $settings:expr, $donnees:expr, $echelle:expr, $preparer:expr) => {{
        let mut trainer = $trainer;
        ($preparer)(&mut trainer);
        // Reprise d'un entraînement interrompu ou prolongé (voir reprise() dans main) : poids ET
        // état de l'optimiseur (moments d'AdamW) de la sauvegarde. Bullet saute de lui-même les
        // positions déjà vues (start_superbatch), le taux d'apprentissage suit le plan complet.
        if let Some((chemin, _)) = reprise() {
            trainer.load_from_checkpoint(&chemin);
            println!("Reprise depuis {chemin}");
        }
        let fichiers: Vec<&str> = $donnees.split(',').map(str::trim).filter(|f| !f.is_empty()).collect();
        if fichiers.iter().all(|f| f.ends_with(".binpack")) {
            // 1 Go de tampon de mélange (≈ 16 M de positions), 4 fils de décodage
            let data_loader = loader::SfBinpackLoader::new_concat_multiple(&fichiers, 1024, 4, entrainement::garder);
            trainer.run(&$schedule, &$settings, &data_loader);
        } else if fichiers.len() == 1 && !fichiers[0].ends_with(".zst") {
            let data_loader = loader::DirectSequentialDataLoader::new(&fichiers);
            trainer.run(&$schedule, &$settings, &data_loader);
        } else {
            eprintln!("données non reconnues : un fichier .data, ou des .binpack décompressés (zstd -d) séparés par des virgules");
            std::process::exit(2);
        }
        if let Ok(fens) = std::env::var("ECHECS_VERIF_FEN") {
            for fen in fens.split(';').map(str::trim).filter(|f| !f.is_empty()) {
                let brut = trainer.eval_raw_output(fen)[0];
                println!("VERIF {fen} | {:.2}", brut * $echelle);
            }
        }
    }};
}

/// Taux d'apprentissage par paliers : `start`, divisé par 1/`gamma` après chaque superbatch de
/// `paliers` (numéros absolus). Remplace StepLR pour choisir précisément chaque baisse.
#[derive(Clone, Debug)]
struct Paliers {
    start: f32,
    gamma: f32,
    paliers: Vec<usize>,
}

impl lr::LrScheduler for Paliers {
    fn lr(&self, _batch: usize, superbatch: usize) -> f32 {
        let baisses = self.paliers.iter().filter(|&&p| superbatch > p).count();
        self.start * self.gamma.powi(baisses as i32)
    }

    fn colourful(&self) -> String {
        format!("départ {} ; ×{} après les superbatches {:?}", self.start, self.gamma, self.paliers)
    }
}

/// Paliers : ECHECS_PALIERS=a,b,… ou, par défaut, 45 % et 90 % du total.
fn paliers(superbatches: usize) -> Vec<usize> {
    if let Ok(v) = std::env::var("ECHECS_PALIERS") {
        let p: Vec<usize> = v.split(',').filter(|s| !s.trim().is_empty())
            .map(|s| s.trim().parse().unwrap_or_else(|_| {
                eprintln!("ECHECS_PALIERS : « {s} » n'est pas un numéro de superbatch");
                std::process::exit(2);
            }))
            .collect();
        if p.windows(2).any(|w| w[0] >= w[1]) || p.iter().any(|&x| x >= superbatches) {
            eprintln!("ECHECS_PALIERS : numéros croissants et inférieurs au total ({superbatches}) attendus");
            std::process::exit(2);
        }
        return p;
    }
    let s = (superbatches * 45 / 100).max(1);
    vec![s, 2 * s].into_iter().filter(|&x| x < superbatches).collect()
}

/// ECHECS_REPRISE=checkpoints/<nom>-<N> : reprendre à partir de la sauvegarde du superbatch N
/// (numéro lu à la fin du nom du dossier, ou ECHECS_REPRISE_DEPUIS=N). Renvoie (dossier, N).
fn reprise() -> Option<(String, usize)> {
    let chemin = std::env::var("ECHECS_REPRISE").ok()?;
    let chemin = chemin.trim_end_matches('/').to_string();
    let n = std::env::var("ECHECS_REPRISE_DEPUIS").ok().and_then(|s| s.parse().ok()).or_else(|| {
        chemin.rsplit('-').next().and_then(|s| s.parse().ok())
    });
    let Some(n) = n else {
        eprintln!("ECHECS_REPRISE : numéro de superbatch introuvable à la fin de « {chemin} » (ou ECHECS_REPRISE_DEPUIS=N)");
        std::process::exit(2);
    };
    if !std::path::Path::new(&format!("{chemin}/optimiser_state")).is_dir() {
        eprintln!("ECHECS_REPRISE : {chemin}/optimiser_state introuvable (dossier de sauvegarde de bullet attendu)");
        std::process::exit(2);
    }
    Some((chemin, n))
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    let donnees = args.get(1).cloned().unwrap_or_else(|| "donnees/melange.data".to_string());
    let superbatches: usize = args.get(2).and_then(|s| s.parse().ok()).unwrap_or(40);
    // Échelle entre centipions et score attendu : cible = sigmoïde(note / échelle).
    // À calibrer sur les données (calibrer_echelle.py) pour que la note et le résultat
    // de la partie racontent la même chose.
    let echelle: f32 = args.get(3).and_then(|s| s.parse().ok()).unwrap_or(400.0);
    // Part du résultat de la partie dans la cible (0 = note de Stockfish seule, 1 = résultat
    // seul). Le résultat voit au-delà de l'horizon de la recherche mais est bruité par les
    // erreurs de jeu ; la meilleure proportion se mesure par match (voir nnue/README.md).
    let poids_resultat: f32 = args.get(4).and_then(|s| s.parse().ok()).unwrap_or(0.4);
    let net_id = args.get(5).cloned().unwrap_or_else(|| "echecs256".to_string());
    let sauvegarde: usize = args.get(6).and_then(|s| s.parse().ok()).unwrap_or(10).max(1);
    let architecture = args.get(7).cloned().unwrap_or_else(|| "256".to_string());
    // « N », « Nx8 », « Nx8k4 » ou « Nx8k8 »
    let (largeur, suite) = architecture.split_once('x').unwrap_or((architecture.as_str(), ""));
    let hl: usize = largeur.parse().unwrap_or(0);
    let (avec_seaux, seaux_roi, menaces) = match suite {
        "" => (false, 1usize, false),
        "8" => (true, 1, false),
        "8k4" => (true, 4, false),
        "8k8" => (true, 8, false),
        "8k8m" => (true, 8, true),
        _ => (false, 0, false),
    };
    if ![256usize, 512, 768, 1024, 1536, 2048].contains(&hl) || seaux_roi == 0 {
        eprintln!("architecture inconnue : {architecture} (N, Nx8, Nx8k4, Nx8k8 ou Nx8k8m, avec N = 256, 512, 768, 1024, 1536 ou 2048)");
        std::process::exit(2);
    }
    println!("Données : {donnees} ; {superbatches} superbatches ; échelle {echelle} ; poids du résultat {poids_resultat} ; nom {net_id} ; sauvegarde toutes les {sauvegarde} superbatches ; architecture {architecture}");

    // Mode vérification : quelques petits lots seulement (voir l'en-tête).
    let lots_verif: Option<usize> = std::env::var("ECHECS_VERIF_LOTS").ok().and_then(|s| s.parse().ok());

    // Reprise : on repart au superbatch suivant la sauvegarde ; le plan (nombre total de
    // superbatches, donc les baisses du taux) est celui donné en argument, qui peut différer de
    // celui de l'entraînement d'origine (prolonger un entraînement de 200 à 400 superbatches).
    let depart_sb = match reprise() {
        Some((chemin, n)) => {
            if n >= superbatches {
                eprintln!("ECHECS_REPRISE : la sauvegarde {chemin} (superbatch {n}) est déjà au-delà des {superbatches} superbatches demandés");
                std::process::exit(2);
            }
            println!("Reprise : superbatches {} à {superbatches}", n + 1);
            n + 1
        }
        None => 1,
    };
    println!("Taux d'apprentissage : 0.001, divisé par 10 après les superbatches {:?}", paliers(superbatches));
    let schedule = TrainingSchedule {
        net_id,
        eval_scale: echelle,
        steps: TrainingSteps {
            batch_size: if lots_verif.is_some() { 1024 } else { 16_384 },
            // 16 384 × 6 104 ≈ 100 millions de positions par superbatch
            batches_per_superbatch: lots_verif.unwrap_or(6104),
            start_superbatch: depart_sb,
            end_superbatch: superbatches,
        },
        wdl_scheduler: wdl::ConstantWDL { value: poids_resultat },
        // Taux d'apprentissage divisé par 10 à chaque palier (ECHECS_PALIERS, ou 45 % et 90 %)
        lr_scheduler: Paliers { start: 0.001, gamma: 0.1, paliers: paliers(superbatches) },
        save_rate: sauvegarde,
    };
    let settings = LocalSettings { threads: 4, test_set: None, output_directory: "checkpoints", batch_queue_size: 64 };

    if menaces {
        // Seaux de roi et menaces : un même jeu de poids commun « l0f » (768 entrées « pièce sur
        // case ») est ajouté aux 8 seaux de roi, aux 45 états de menace et au bloc « clouée ». Il apprend ce que vaut
        // une pièce sur une case quels que soient le seau et l'état ; chaque bloc n'apprend que sa
        // correction (les états rares restent ainsi raisonnables). Replié à l'enregistrement.
        let (disposition, nb_roi) = disposition_roi(8);
        let blocs = nb_roi + entrainement::menaces::BLOCS_MENACES;
        entrainer!(
            ValueTrainerBuilder::default()
                .dual_perspective()
                .optimiser(AdamW)
                .inputs(entrainement::menaces::ChessMenaces::new(disposition, nb_roi))
                .output_buckets(MaterialCount::<SEAUX>)
                .save_format(&[
                    SavedFormat::id("l0w")
                        .transform(move |store, poids| {
                            let commun = store.get("l0f").values.f32().repeat(blocs);
                            poids.into_iter().zip(commun).map(|(a, b)| a + b).collect()
                        })
                        .round()
                        .quantise::<i16>(QA),
                    SavedFormat::id("l0b").round().quantise::<i16>(QA),
                    SavedFormat::id("l1w").round().quantise::<i16>(QB).transpose(),
                    SavedFormat::id("l1b").round().quantise::<i16>(QA * QB),
                ])
                .loss_fn(|output, target| output.sigmoid().squared_error(target))
                .build(|builder, stm_inputs, ntm_inputs, output_buckets| {
                    let l0f = builder.new_weights("l0f", Shape::new(hl, 768), InitSettings::Zeroed);
                    let commun = l0f.repeat(blocs);
                    let mut l0 = builder.new_affine("l0", 768 * blocs, hl);
                    l0.weights = l0.weights + commun;
                    let l1 = builder.new_affine("l1", 2 * hl, SEAUX);
                    let stm_hidden = l0.forward(stm_inputs).screlu();
                    let ntm_hidden = l0.forward(ntm_inputs).screlu();
                    l1.forward(stm_hidden.concat(ntm_hidden)).select(output_buckets)
                }),
            schedule, settings, donnees, echelle,
            |t: &mut _| {
                let ecretage = AdamWParams { max_weight: 0.99, min_weight: -0.99, ..Default::default() };
                let t: &mut bullet::value::ValueTrainer<_, _, _> = t;
                t.optimiser.set_params_for_weight("l0w", ecretage);
                t.optimiser.set_params_for_weight("l0f", ecretage);
            }
        );
    } else if seaux_roi > 1 {
        let (disposition, nb_roi) = disposition_roi(seaux_roi);
        // Seaux de roi avec factorisation : un jeu de poids commun « l0f » (768 entrées) apprend
        // ce qui vaut quel que soit le seau, à partir de toutes les positions ; chaque seau
        // n'apprend que sa correction. À l'enregistrement, l0f est ajouté à chaque seau : le
        // moteur ne voit qu'une première couche de 4 × 768 entrées. Écrêtage des poids resserré
        // à ±0,99 pour que la somme (au plus ±1,98) se quantifie comme les autres réseaux.
        entrainer!(
            ValueTrainerBuilder::default()
                .dual_perspective()
                .optimiser(AdamW)
                .inputs(ChessBucketsMirrored::new(disposition))
                .output_buckets(MaterialCount::<SEAUX>)
                .save_format(&[
                    SavedFormat::id("l0w")
                        .transform(move |store, poids| {
                            let commun = store.get("l0f").values.f32().repeat(nb_roi);
                            poids.into_iter().zip(commun).map(|(a, b)| a + b).collect()
                        })
                        .round()
                        .quantise::<i16>(QA),
                    SavedFormat::id("l0b").round().quantise::<i16>(QA),
                    SavedFormat::id("l1w").round().quantise::<i16>(QB).transpose(),
                    SavedFormat::id("l1b").round().quantise::<i16>(QA * QB),
                ])
                .loss_fn(|output, target| output.sigmoid().squared_error(target))
                .build(|builder, stm_inputs, ntm_inputs, output_buckets| {
                    let l0f = builder.new_weights("l0f", Shape::new(hl, 768), InitSettings::Zeroed);
                    let commun = l0f.repeat(nb_roi);
                    let mut l0 = builder.new_affine("l0", 768 * nb_roi, hl);
                    l0.weights = l0.weights + commun;
                    let l1 = builder.new_affine("l1", 2 * hl, SEAUX);
                    let stm_hidden = l0.forward(stm_inputs).screlu();
                    let ntm_hidden = l0.forward(ntm_inputs).screlu();
                    l1.forward(stm_hidden.concat(ntm_hidden)).select(output_buckets)
                }),
            schedule, settings, donnees, echelle,
            |t: &mut _| {
                let ecretage = AdamWParams { max_weight: 0.99, min_weight: -0.99, ..Default::default() };
                let t: &mut bullet::value::ValueTrainer<_, _, _> = t;
                t.optimiser.set_params_for_weight("l0w", ecretage);
                t.optimiser.set_params_for_weight("l0f", ecretage);
            }
        );
    } else if !avec_seaux {
        // Sortie unique : poids de sortie [2 × hl], d'abord le camp au trait puis l'autre.
        entrainer!(
            ValueTrainerBuilder::default()
                .dual_perspective()
                .optimiser(AdamW)
                .inputs(Chess768)
                .save_format(&[
                    SavedFormat::id("l0w").round().quantise::<i16>(QA),
                    SavedFormat::id("l0b").round().quantise::<i16>(QA),
                    SavedFormat::id("l1w").round().quantise::<i16>(QB),
                    SavedFormat::id("l1b").round().quantise::<i16>(QA * QB),
                ])
                // Cible = poids × résultat + (1 − poids) × sigmoïde(note de Stockfish / échelle)
                .loss_fn(|output, target| output.sigmoid().squared_error(target))
                .build(|builder, stm_inputs, ntm_inputs| {
                    let l0 = builder.new_affine("l0", 768, hl);
                    let l1 = builder.new_affine("l1", 2 * hl, 1);
                    let stm_hidden = l0.forward(stm_inputs).screlu();
                    let ntm_hidden = l0.forward(ntm_inputs).screlu();
                    l1.forward(stm_hidden.concat(ntm_hidden))
                }),
            schedule, settings, donnees, echelle
        );
    } else {
        // Seaux de sortie : poids de sortie transposés en [seau][2 × hl] pour que chaque seau
        // soit contigu (lecture directe par le moteur), puis un biais par seau.
        entrainer!(
            ValueTrainerBuilder::default()
                .dual_perspective()
                .optimiser(AdamW)
                .inputs(Chess768)
                .output_buckets(MaterialCount::<SEAUX>)
                .save_format(&[
                    SavedFormat::id("l0w").round().quantise::<i16>(QA),
                    SavedFormat::id("l0b").round().quantise::<i16>(QA),
                    SavedFormat::id("l1w").round().quantise::<i16>(QB).transpose(),
                    SavedFormat::id("l1b").round().quantise::<i16>(QA * QB),
                ])
                .loss_fn(|output, target| output.sigmoid().squared_error(target))
                .build(|builder, stm_inputs, ntm_inputs, output_buckets| {
                    let l0 = builder.new_affine("l0", 768, hl);
                    let l1 = builder.new_affine("l1", 2 * hl, SEAUX);
                    let stm_hidden = l0.forward(stm_inputs).screlu();
                    let ntm_hidden = l0.forward(ntm_inputs).screlu();
                    l1.forward(stm_hidden.concat(ntm_hidden)).select(output_buckets)
                }),
            schedule, settings, donnees, echelle
        );
    }
}
