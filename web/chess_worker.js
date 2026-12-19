// SPDX-License-Identifier: GPL-3.0-or-later
// chess_worker.js — Fait tourner le moteur WebAssembly (chess_engine.js/.wasm) dans un Web Worker :
// la recherche bloque ce fil-ci, jamais la page.
//
// Messages reçus :
//   { type: 'init', version }
//   { type: 'search', id, positions: [fen…], level, timeMs, analysis, seed }
//   { type: 'newGame' }
// Messages envoyés :
//   { type: 'ready' }   ou   { type: 'error', message }
//   { type: 'info', id, depth, score, mate, text, nodes, timeMs }   (analyse : à chaque profondeur)
//   { type: 'result', id, … }                                       (JSON de echecs_search)
//
// Une recherche ne peut pas être interrompue de l'intérieur : la page termine le worker et en
// relance un autre quand elle n'a plus besoin du résultat (voir Engine.cancelAll).
'use strict';

let engine = null;
let search = null;
const queue = [];

function run(msg) {
    if (msg.type === 'newGame') { engine._echecs_new_game(); return; }
    if (msg.type !== 'search') return;
    const text = search(msg.positions.join('\n'), msg.level | 0, msg.timeMs | 0, msg.analysis ? 1 : 0,
                        msg.id | 0, Math.floor(msg.seed || Math.random() * 4294967296));
    let res;
    try { res = JSON.parse(text); } catch (e) { res = { ok: false, error: 'json' }; }
    res.type = 'result';
    res.id = msg.id;
    self.postMessage(res);
}

self.onmessage = async (ev) => {
    const msg = ev.data;
    if (msg.type !== 'init') {
        if (!engine) queue.push(msg); else run(msg);
        return;
    }
    try {
        const v = msg.version ? '?v=' + encodeURIComponent(msg.version) : '';
        importScripts('chess_engine.js' + v);
        engine = await ChessEngineModule({
            // Le .wasm est chargé par le .js : on lui passe le même marqueur de version,
            // sinon un ancien .wasm resté en cache pourrait être utilisé avec le nouveau .js.
            locateFile: (p) => p.endsWith('.wasm') ? p + v : p,
        });
        engine._echecs_init(32);
        search = engine.cwrap('echecs_search', 'string', ['string', 'number', 'number', 'number', 'number', 'number']);
        self.postMessage({ type: 'ready' });
        while (queue.length) run(queue.shift());
    } catch (e) {
        self.postMessage({ type: 'error', message: String(e && e.message || e) });
    }
};
