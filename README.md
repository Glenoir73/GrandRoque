# GrandRoque

GrandRoque is a UCI chess engine written in C++, with its own NNUE network trained with
[bullet](https://github.com/jw1912/bullet). This repository also contains the graphical
clients that use the same engine (Windows, Linux, Android, web), and the tools used to
generate training data, train networks, test and tune the engine.

**Download binaries:** [Releases](https://github.com/Glenoir73/GrandRoque/releases) — Windows
and Linux x86-64 (AVX2 and SSE4.2), single static files with the network embedded.

## Engine

- **Evaluation:** NNUE, (768×8 king buckets → 1536)×2 → SCReLU → 8 output buckets, int16
  quantisation, AVX2 with a generic fallback, incremental updates with Finny tables.
- **Search:** principal variation search with aspiration windows, staged move ordering with
  history, continuation and capture histories, reverse futility pruning, razoring, null move
  with verification, ProbCut, late move reductions and pruning, SEE pruning, singular, double
  and negative extensions, correction history (pawn, minor and non-pawn keys), Lazy SMP.
- **Time management:** soft/hard limits, extended when the best move is unstable, takes a
  small share of nodes, or when the score drops (tuned by SPSA).
- **Endgames:** Syzygy tablebases through [Fathom](https://github.com/jdart1/Fathom) (MIT).
- **Chess960**, large pages (Linux THP, Windows large pages when allowed).

## Building

The network is in `reseau/` (19 MB binary, described with its SHA-256 in `reseau/reseau.txt`).
`nnue/reseau.sh` checks it and generates `core/engine/nnue_reseau.inc` (73 MB of C source,
not stored in Git); the build scripts call it automatically.

```
./uci/build.sh                 # UCI engine, -march=native, PGO   ->  uci/echecs-uci
./uci/echecs-uci bench         # Nodes searched : 1137731
./uci/publier.sh               # release builds: Linux and Windows (MinGW, PGO under Wine)
```

Requirements: g++ (C++17), python3. Windows binaries are cross-compiled with
MinGW-w64 (`g++-mingw-w64-x86-64-posix`); `wine` enables PGO for them.

Other targets: `linux/` (Qt 6, CMake), `windows/` (Win32 + Direct2D, Visual Studio or
`windows/build_mingw.sh`), `android/` (Kotlin + Compose, Android Studio), `web/`
(WebAssembly, `web/build_wasm.sh`).

## Repository layout

```
reseau/          the NNUE network embedded in the engine
core/engine/     the engine: board, move generation, search, NNUE, Syzygy (Fathom)
core/game/       game rules, notation, translations
core/net/        online play client
core/tests/      tests (core/tests/run.sh)
uci/             UCI front-end, build and release scripts
desktop/ windows/ linux/ android/ web/   graphical clients
bot/             online play bot
nnue/            data generation (gen_donnees.py), training (entrainement/, bullet),
                 testing (tester.sh, fastchess SPRT), tuning (spsa.py), notes (README.md)
```

Most comments and documentation are in French (`LISEZMOI.md`, `nnue/README.md`).

## License

GrandRoque is free software: you can redistribute it and/or modify it under the terms of the
GNU General Public License as published by the Free Software Foundation, either version 3 of
the License, or (at your option) any later version. See `LICENSE`.

Fathom (`core/engine/fathom/`) is distributed under the MIT licence (see its `LICENSE` file).

## Training data

The current network was trained on about 12 billion positions: about 93 % derived from the
Leela Chess Zero training data, in the form published by the Stockfish project, and about 7 %
from Stockfish self-play games generated for this project. The Leela Chess Zero training data
is made available under the
[Open Database License (ODbL 1.0)](https://opendatacommons.org/licenses/odbl/1-0/); any
rights in its individual contents are licensed under the Database Contents License. The
GrandRoque network is a work produced from that database.

Positions for the next networks are now generated from games of GrandRoque against itself and
against several open source engines, all positions being scored by GrandRoque itself.

## Acknowledgements

Stockfish (ideas of the search; no code copied), bullet (network training), Leela Chess Zero
and the Stockfish project (training data), Fathom (Syzygy tablebase probing), fastchess and
OpenBench (testing and tuning methods).
