// SPDX-License-Identifier: GPL-3.0-or-later
// sw.js — Service worker de la version installable (PWA) : le jeu contre l'ordinateur
// marche hors ligne. Le jeu en ligne (api.php) n'est jamais mis en cache.
//
// Après une mise à jour des fichiers, augmenter VERSION : l'ancien cache est alors supprimé.
// (La page est de toute façon toujours redemandée au réseau en premier ; le moteur, chargé
// avec ?v=ENGINE_VERSION, est rechargé dès que ce numéro change dans index.html.)
'use strict';
const VERSION = 'echecs-35';
const FICHIERS = ["./", "index.html", "chess_worker.js", "chess_engine.js", "chess_engine.wasm", "manifest.webmanifest", "icones/icon-192.png", "icones/icon-512.png", "icones/maskable-512.png", "icones/apple-touch-icon.png"];

self.addEventListener('install', (ev) => {
    ev.waitUntil(caches.open(VERSION).then(c => c.addAll(FICHIERS)).then(() => self.skipWaiting()));
});

self.addEventListener('activate', (ev) => {
    ev.waitUntil(caches.keys()
        .then(cles => Promise.all(cles.filter(k => k !== VERSION).map(k => caches.delete(k))))
        .then(() => self.clients.claim()));
});

self.addEventListener('fetch', (ev) => {
    const req = ev.request;
    const url = new URL(req.url);
    if (req.method !== 'GET' || url.origin !== location.origin || url.pathname.endsWith('api.php')) return;

    // La page : réseau d'abord (les mises à jour arrivent tout de suite), cache hors ligne.
    if (req.mode === 'navigate') {
        ev.respondWith(fetch(req).then(r => {
            const copie = r.clone();
            caches.open(VERSION).then(c => c.put('index.html', copie));
            return r;
        }).catch(() => caches.match('index.html')));
        return;
    }

    // Le reste : la version exacte en cache si elle y est ; sinon le réseau (et on la garde) ;
    // hors ligne, n'importe quelle version en cache du même fichier (sans tenir compte de ?v=).
    ev.respondWith(caches.match(req).then(exact => exact || fetch(req).then(r => {
        if (r.ok) { const copie = r.clone(); caches.open(VERSION).then(c => c.put(req, copie)); }
        return r;
    }).catch(() => caches.match(req, { ignoreSearch: true }))));
});
