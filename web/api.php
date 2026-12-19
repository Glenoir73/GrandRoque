<?php
// SPDX-License-Identifier: GPL-3.0-or-later
/**
 * Échecs en ligne - API backend
 * PHP + SQLite, synchronisation par sondage (polling), sans WebSocket.
 * p1 démarre en bas (lignes 6-7, comme "moi" en solo), p2 démarre en haut (lignes 0-1).
 */

declare(strict_types=1);
header('Content-Type: application/json; charset=utf-8');

const ONLINE_THRESHOLD = 15;
// Dix minutes. Deux minutes suffisaient tant que les clients etaient des ordinateurs ; un
// telephone, lui, suspend ses coroutines des que l'ecran se verrouille ou qu'une autre
// application passe devant. Avec l'ancien delai, regarder un message pendant une partie la
// faisait declarer abandonnee. Dix minutes couvrent une interruption ordinaire sans laisser
// trainer indefiniment les sessions vraiment mortes.
const SESSION_TIMEOUT = 600;
const CHALLENGE_TIMEOUT = 60;
const KNIGHT_DELTAS = [[-2,-1],[-2,1],[-1,-2],[-1,2],[1,-2],[1,2],[2,-1],[2,1]];
const BISHOP_DIRS = [[-1,-1],[-1,1],[1,-1],[1,1]];
const ROOK_DIRS = [[-1,0],[1,0],[0,-1],[0,1]];
const KING_DELTAS = [[-1,-1],[-1,1],[1,-1],[1,1],[-1,0],[1,0],[0,-1],[0,1]];

$dbFile = __DIR__ . '/echecs.sqlite';
try {
    $pdo = new PDO('sqlite:' . $dbFile);
    $pdo->setAttribute(PDO::ATTR_ERRMODE, PDO::ERRMODE_EXCEPTION);
    $pdo->exec('PRAGMA journal_mode=WAL;');
    $pdo->exec('PRAGMA busy_timeout=5000;');
} catch (Throwable $e) {
    json_out(['error' => 'db_connection_failed', 'detail' => $e->getMessage()], 500);
}

$pdo->exec("CREATE TABLE IF NOT EXISTS sessions (
    token TEXT PRIMARY KEY, pseudo TEXT NOT NULL, last_seen INTEGER NOT NULL,
    status TEXT NOT NULL DEFAULT 'lobby', game_id INTEGER
)");
$pdo->exec("CREATE TABLE IF NOT EXISTS challenges (
    id INTEGER PRIMARY KEY AUTOINCREMENT, from_token TEXT NOT NULL, from_pseudo TEXT NOT NULL,
    to_token TEXT NOT NULL, status TEXT NOT NULL DEFAULT 'pending', game_id INTEGER, created_at INTEGER NOT NULL
)");
$pdo->exec("CREATE TABLE IF NOT EXISTS games (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    player1 TEXT NOT NULL, pseudo1 TEXT NOT NULL,
    player2 TEXT NOT NULL, pseudo2 TEXT NOT NULL,
    board TEXT NOT NULL,
    en_passant TEXT,
    current_turn TEXT NOT NULL,
    status TEXT NOT NULL DEFAULT 'playing',
    draw_reason TEXT,
    position_history TEXT NOT NULL DEFAULT '[]',
    halfmove_clock INTEGER NOT NULL DEFAULT 0,
    updated_at INTEGER NOT NULL, created_at INTEGER NOT NULL
)");
// Migration légère : ajoute les colonnes si la base existait déjà avant cette mise à jour
$existingCols = array_column($pdo->query("PRAGMA table_info(games)")->fetchAll(PDO::FETCH_ASSOC), 'name');
if (!in_array('draw_reason', $existingCols, true)) $pdo->exec("ALTER TABLE games ADD COLUMN draw_reason TEXT");
if (!in_array('position_history', $existingCols, true)) $pdo->exec("ALTER TABLE games ADD COLUMN position_history TEXT NOT NULL DEFAULT '[]'");
if (!in_array('halfmove_clock', $existingCols, true)) $pdo->exec("ALTER TABLE games ADD COLUMN halfmove_clock INTEGER NOT NULL DEFAULT 0");

// ---------- Utilitaires génériques ----------
function json_out(array $data, int $code = 200): void { http_response_code($code); echo json_encode($data); exit; }
function input(string $key, $default = null) { return $_REQUEST[$key] ?? $default; }
// Tronque un pseudonyme a N CARACTERES sans jamais couper une sequence UTF-8. mbstring est
// presente presque partout, mais pas garantie : le repli par expression reguliere en /u fait
// le meme travail, et un pseudonyme qui ne serait pas de l'UTF-8 valide est alors rejete vers
// un decoupage par octets, faute de mieux.
function pseudo_tronquer(string $pseudo, int $maximum): string {
    if (function_exists('mb_substr')) return mb_substr($pseudo, 0, $maximum, 'UTF-8');
    if (preg_match('/^.{0,' . $maximum . '}/us', $pseudo, $m)) return $m[0];
    return substr($pseudo, 0, $maximum);
}

function require_token(PDO $pdo, string $token): array {
    $stmt = $pdo->prepare('SELECT * FROM sessions WHERE token = ?');
    $stmt->execute([$token]);
    $row = $stmt->fetch(PDO::FETCH_ASSOC);
    if (!$row) json_out(['error' => 'not_registered'], 401);
    return $row;
}

// ---------- Moteur de règles (port du moteur JS) ----------
function inBounds(int $r, int $c): bool { return $r >= 0 && $r < 8 && $c >= 0 && $c < 8; }
function otherOwner(string $o): string { return $o === 'p1' ? 'p2' : 'p1'; }

function initialBoard(): array {
    $b = [];
    for ($r = 0; $r < 8; $r++) $b[$r] = array_fill(0, 8, null);
    $backRow = ['r','n','b','q','k','b','n','r'];
    for ($c = 0; $c < 8; $c++) {
        $b[0][$c] = ['type' => $backRow[$c], 'owner' => 'p2', 'hasMoved' => false];
        $b[1][$c] = ['type' => 'p', 'owner' => 'p2', 'hasMoved' => false];
        $b[6][$c] = ['type' => 'p', 'owner' => 'p1', 'hasMoved' => false];
        $b[7][$c] = ['type' => $backRow[$c], 'owner' => 'p1', 'hasMoved' => false];
    }
    return $b;
}
function findKing(array $board, string $owner): ?array {
    for ($r = 0; $r < 8; $r++) for ($c = 0; $c < 8; $c++) {
        $p = $board[$r][$c];
        if ($p && $p['owner'] === $owner && $p['type'] === 'k') return ['r' => $r, 'c' => $c];
    }
    return null;
}
function isSquareAttacked(array $board, int $r, int $c, string $byOwner): bool {
    $pawnDir = $byOwner === 'p1' ? 1 : -1;
    foreach ([-1, 1] as $dc) {
        $pr = $r + $pawnDir; $pc = $c + $dc;
        if (inBounds($pr, $pc) && $board[$pr][$pc] && $board[$pr][$pc]['owner'] === $byOwner && $board[$pr][$pc]['type'] === 'p') return true;
    }
    foreach (KNIGHT_DELTAS as [$dr, $dc]) {
        $nr = $r + $dr; $nc = $c + $dc;
        if (inBounds($nr, $nc) && $board[$nr][$nc] && $board[$nr][$nc]['owner'] === $byOwner && $board[$nr][$nc]['type'] === 'n') return true;
    }
    foreach (KING_DELTAS as [$dr, $dc]) {
        $nr = $r + $dr; $nc = $c + $dc;
        if (inBounds($nr, $nc) && $board[$nr][$nc] && $board[$nr][$nc]['owner'] === $byOwner && $board[$nr][$nc]['type'] === 'k') return true;
    }
    foreach (ROOK_DIRS as [$dr, $dc]) {
        $nr = $r + $dr; $nc = $c + $dc;
        while (inBounds($nr, $nc)) {
            if ($board[$nr][$nc]) { if ($board[$nr][$nc]['owner'] === $byOwner && in_array($board[$nr][$nc]['type'], ['r','q'], true)) return true; break; }
            $nr += $dr; $nc += $dc;
        }
    }
    foreach (BISHOP_DIRS as [$dr, $dc]) {
        $nr = $r + $dr; $nc = $c + $dc;
        while (inBounds($nr, $nc)) {
            if ($board[$nr][$nc]) { if ($board[$nr][$nc]['owner'] === $byOwner && in_array($board[$nr][$nc]['type'], ['b','q'], true)) return true; break; }
            $nr += $dr; $nc += $dc;
        }
    }
    return false;
}
function isKingInCheck(array $board, string $owner): bool {
    $k = findKing($board, $owner);
    if (!$k) return false;
    return isSquareAttacked($board, $k['r'], $k['c'], otherOwner($owner));
}

function pawnMoves(array $board, int $r, int $c, array $piece, ?array $enPassant): array {
    $moves = [];
    $dir = $piece['owner'] === 'p1' ? -1 : 1;
    $startRow = $piece['owner'] === 'p1' ? 6 : 1;
    $promRow = $piece['owner'] === 'p1' ? 0 : 7;
    if (inBounds($r + $dir, $c) && $board[$r + $dir][$c] === null) {
        if ($r + $dir === $promRow) {
            foreach (['q','r','b','n'] as $promo) $moves[] = ['fromR'=>$r,'fromC'=>$c,'toR'=>$r+$dir,'toC'=>$c,'promotion'=>$promo];
        } else {
            $moves[] = ['fromR'=>$r,'fromC'=>$c,'toR'=>$r+$dir,'toC'=>$c];
        }
        if ($r === $startRow && $board[$r+2*$dir][$c] === null) {
            $moves[] = ['fromR'=>$r,'fromC'=>$c,'toR'=>$r+2*$dir,'toC'=>$c,'doubleStep'=>true];
        }
    }
    foreach ([-1, 1] as $dc) {
        $nr = $r + $dir; $nc = $c + $dc;
        if (!inBounds($nr, $nc)) continue;
        if ($board[$nr][$nc] && $board[$nr][$nc]['owner'] !== $piece['owner']) {
            if ($nr === $promRow) {
                foreach (['q','r','b','n'] as $promo) $moves[] = ['fromR'=>$r,'fromC'=>$c,'toR'=>$nr,'toC'=>$nc,'promotion'=>$promo];
            } else {
                $moves[] = ['fromR'=>$r,'fromC'=>$c,'toR'=>$nr,'toC'=>$nc];
            }
        } elseif ($enPassant && $enPassant['r'] === $nr && $enPassant['c'] === $nc) {
            $moves[] = ['fromR'=>$r,'fromC'=>$c,'toR'=>$nr,'toC'=>$nc,'isEnPassant'=>true,'capturedR'=>$r,'capturedC'=>$nc];
        }
    }
    return $moves;
}
function knightMoves(array $board, int $r, int $c, array $piece): array {
    $moves = [];
    foreach (KNIGHT_DELTAS as [$dr, $dc]) {
        $nr = $r + $dr; $nc = $c + $dc;
        if (!inBounds($nr, $nc)) continue;
        if (!$board[$nr][$nc] || $board[$nr][$nc]['owner'] !== $piece['owner']) $moves[] = ['fromR'=>$r,'fromC'=>$c,'toR'=>$nr,'toC'=>$nc];
    }
    return $moves;
}
function slidingMoves(array $board, int $r, int $c, array $piece, array $dirs): array {
    $moves = [];
    foreach ($dirs as [$dr, $dc]) {
        $nr = $r + $dr; $nc = $c + $dc;
        while (inBounds($nr, $nc)) {
            if (!$board[$nr][$nc]) { $moves[] = ['fromR'=>$r,'fromC'=>$c,'toR'=>$nr,'toC'=>$nc]; }
            else { if ($board[$nr][$nc]['owner'] !== $piece['owner']) $moves[] = ['fromR'=>$r,'fromC'=>$c,'toR'=>$nr,'toC'=>$nc]; break; }
            $nr += $dr; $nc += $dc;
        }
    }
    return $moves;
}
function kingMoves(array $board, int $r, int $c, array $piece): array {
    $moves = [];
    foreach (KING_DELTAS as [$dr, $dc]) {
        $nr = $r + $dr; $nc = $c + $dc;
        if (!inBounds($nr, $nc)) continue;
        if (!$board[$nr][$nc] || $board[$nr][$nc]['owner'] !== $piece['owner']) $moves[] = ['fromR'=>$r,'fromC'=>$c,'toR'=>$nr,'toC'=>$nc];
    }
    if (!$piece['hasMoved'] && !isKingInCheck($board, $piece['owner'])) {
        $row = $r; $opp = otherOwner($piece['owner']);
        $rookK = $board[$row][7];
        if ($rookK && $rookK['type']==='r' && $rookK['owner']===$piece['owner'] && !$rookK['hasMoved'] &&
            !$board[$row][5] && !$board[$row][6] && !isSquareAttacked($board,$row,5,$opp) && !isSquareAttacked($board,$row,6,$opp)) {
            $moves[] = ['fromR'=>$r,'fromC'=>$c,'toR'=>$row,'toC'=>6,'castle'=>'kingside'];
        }
        $rookQ = $board[$row][0];
        if ($rookQ && $rookQ['type']==='r' && $rookQ['owner']===$piece['owner'] && !$rookQ['hasMoved'] &&
            !$board[$row][1] && !$board[$row][2] && !$board[$row][3] && !isSquareAttacked($board,$row,3,$opp) && !isSquareAttacked($board,$row,2,$opp)) {
            $moves[] = ['fromR'=>$r,'fromC'=>$c,'toR'=>$row,'toC'=>2,'castle'=>'queenside'];
        }
    }
    return $moves;
}

function applyMoveToBoard(array &$board, array $move): ?array {
    $piece = $board[$move['fromR']][$move['fromC']];
    $piece['hasMoved'] = true;
    $board[$move['fromR']][$move['fromC']] = null;
    $newEnPassant = null;
    if (!empty($move['isEnPassant'])) $board[$move['capturedR']][$move['capturedC']] = null;
    if (!empty($move['castle'])) {
        $row = $move['fromR'];
        if ($move['castle'] === 'kingside') { $rook = $board[$row][7]; $rook['hasMoved']=true; $board[$row][7]=null; $board[$row][5]=$rook; }
        else { $rook = $board[$row][0]; $rook['hasMoved']=true; $board[$row][0]=null; $board[$row][3]=$rook; }
    }
    if (!empty($move['doubleStep'])) $newEnPassant = ['r' => intdiv($move['fromR'] + $move['toR'], 2), 'c' => $move['fromC']];
    if (!empty($move['promotion'])) $piece['type'] = $move['promotion'];
    $board[$move['toR']][$move['toC']] = $piece;
    return $newEnPassant;
}

function generatePseudoMoves(array $board, string $owner, ?array $enPassant): array {
    $moves = [];
    for ($r = 0; $r < 8; $r++) for ($c = 0; $c < 8; $c++) {
        $piece = $board[$r][$c];
        if (!$piece || $piece['owner'] !== $owner) continue;
        if ($piece['type'] === 'p') $moves = array_merge($moves, pawnMoves($board, $r, $c, $piece, $enPassant));
        elseif ($piece['type'] === 'n') $moves = array_merge($moves, knightMoves($board, $r, $c, $piece));
        elseif ($piece['type'] === 'b') $moves = array_merge($moves, slidingMoves($board, $r, $c, $piece, BISHOP_DIRS));
        elseif ($piece['type'] === 'r') $moves = array_merge($moves, slidingMoves($board, $r, $c, $piece, ROOK_DIRS));
        elseif ($piece['type'] === 'q') $moves = array_merge($moves, slidingMoves($board, $r, $c, $piece, array_merge(BISHOP_DIRS, ROOK_DIRS)));
        elseif ($piece['type'] === 'k') $moves = array_merge($moves, kingMoves($board, $r, $c, $piece));
    }
    return $moves;
}
function getAllLegalMoves(array $board, string $owner, ?array $enPassant): array {
    $pseudo = generatePseudoMoves($board, $owner, $enPassant);
    $legal = [];
    foreach ($pseudo as $move) {
        $b2 = $board;
        applyMoveToBoard($b2, $move);
        if (!isKingInCheck($b2, $owner)) $legal[] = $move;
    }
    return $legal;
}

// Clé de position (equivalent de boardToFEN cote JS) : sert a detecter la triple repetition.
function positionKey(array $board, string $turn, ?array $enPassant): string {
    $s = $turn;
    for ($r = 0; $r < 8; $r++) {
        for ($c = 0; $c < 8; $c++) {
            $p = $board[$r][$c];
            $s .= $p ? ($p['owner'][1] . $p['type']) : '.';
        }
    }
    $p1King = $board[7][4]; $p2King = $board[0][4];
    if ($p1King && $p1King['type'] === 'k' && !$p1King['hasMoved']) {
        $rk = $board[7][7]; $rq = $board[7][0];
        if ($rk && $rk['type'] === 'r' && !$rk['hasMoved']) $s .= 'K';
        if ($rq && $rq['type'] === 'r' && !$rq['hasMoved']) $s .= 'Q';
    }
    if ($p2King && $p2King['type'] === 'k' && !$p2King['hasMoved']) {
        $rk = $board[0][7]; $rq = $board[0][0];
        if ($rk && $rk['type'] === 'r' && !$rk['hasMoved']) $s .= 'k';
        if ($rq && $rq['type'] === 'r' && !$rq['hasMoved']) $s .= 'q';
    }
    $s .= $enPassant ? ('ep' . $enPassant['r'] . '-' . $enPassant['c']) : '';
    return $s;
}

function movesMatch(array $a, array $b): bool {
    if ((int)($a['fromR'] ?? -1) !== (int)$b['fromR'] || (int)($a['fromC'] ?? -1) !== (int)$b['fromC']) return false;
    if ((int)($a['toR'] ?? -1) !== (int)$b['toR'] || (int)($a['toC'] ?? -1) !== (int)$b['toC']) return false;
    $aPromo = $a['promotion'] ?? null;
    $bPromo = $b['promotion'] ?? null;
    return $aPromo === $bPromo;
}

function maybe_gc(PDO $pdo): void {
    if (random_int(1, 8) !== 1) return;
    $now = time();
    $cutoff = $now - SESSION_TIMEOUT;
    $stmt = $pdo->prepare('SELECT token, game_id FROM sessions WHERE last_seen < ? AND game_id IS NOT NULL');
    $stmt->execute([$cutoff]);
    foreach ($stmt->fetchAll(PDO::FETCH_ASSOC) as $row) {
        $pdo->prepare("UPDATE games SET status='abandoned', updated_at=? WHERE id=? AND status='playing'")->execute([$now, $row['game_id']]);
    }
    $pdo->prepare('DELETE FROM sessions WHERE last_seen < ?')->execute([$cutoff]);
    $pdo->prepare("DELETE FROM challenges WHERE status='pending' AND created_at < ?")->execute([$now - CHALLENGE_TIMEOUT]);
    $pdo->prepare("DELETE FROM challenges WHERE status IN ('accepted','declined','cancelled') AND created_at < ?")->execute([$now - 300]);
    $pdo->prepare("DELETE FROM games WHERE status='abandoned' AND updated_at < ?")->execute([$now - 3600]);
}

$action = input('action', '');
maybe_gc($pdo);

switch ($action) {

    case 'register': {
        $pseudo = trim((string)input('pseudo', ''));
        // Tronquer en CARACTERES et non en octets. substr() coupait a l'octet : un pseudonyme
        // de plus de 20 octets pouvait etre sectionne au milieu d'une sequence UTF-8, et le
        // nom stocke devenait invalide — affiche comme un caractere de remplacement sur le
        // web, et illisible pour la conversion vers UTF-16 du client Windows. « Ordinateur
        // debutant » accentue tient en 19 caracteres mais 20 octets : c'est tout juste le
        // genre de nom qui tombait dans le piege.
        $pseudo = pseudo_tronquer($pseudo, 20);
        if ($pseudo === '') $pseudo = 'Joueur' . substr(bin2hex(random_bytes(2)), 0, 4);
        $token = bin2hex(random_bytes(16));
        $now = time();
        $pdo->prepare('INSERT INTO sessions (token, pseudo, last_seen, status, game_id) VALUES (?, ?, ?, ?, NULL)')->execute([$token, $pseudo, $now, 'lobby']);
        json_out(['token' => $token, 'pseudo' => $pseudo]);
    }

    case 'poll': {
        $token = (string)input('token', '');
        $session = require_token($pdo, $token);
        $now = time();
        $pdo->prepare('UPDATE sessions SET last_seen = ? WHERE token = ?')->execute([$now, $token]);
        $online = $pdo->prepare("SELECT token, pseudo FROM sessions WHERE status = 'lobby' AND last_seen > ? AND token != ? ORDER BY pseudo COLLATE NOCASE");
        $online->execute([$now - ONLINE_THRESHOLD, $token]);
        $incoming = $pdo->prepare("SELECT id, from_token, from_pseudo, created_at FROM challenges WHERE to_token = ? AND status = 'pending' ORDER BY created_at DESC");
        $incoming->execute([$token]);
        json_out([
            'status' => $session['status'],
            'game_id' => $session['game_id'] !== null ? (int)$session['game_id'] : null,
            'online_players' => $online->fetchAll(PDO::FETCH_ASSOC),
            'incoming_challenges' => $incoming->fetchAll(PDO::FETCH_ASSOC),
        ]);
    }

    case 'challenge': {
        $token = (string)input('token', '');
        $target = (string)input('target', '');
        $session = require_token($pdo, $token);
        $targetSession = require_token($pdo, $target);
        if ($session['status'] !== 'lobby' || $targetSession['status'] !== 'lobby') json_out(['error' => 'player_unavailable'], 409);
        $now = time();
        $pdo->prepare('INSERT INTO challenges (from_token, from_pseudo, to_token, status, created_at) VALUES (?, ?, ?, ?, ?)')->execute([$token, $session['pseudo'], $target, 'pending', $now]);
        $challengeId = (int)$pdo->lastInsertId();
        $pdo->prepare("UPDATE sessions SET status='waiting' WHERE token = ?")->execute([$token]);
        json_out(['challenge_id' => $challengeId]);
    }

    case 'challenge_status': {
        $token = (string)input('token', '');
        $challengeId = (int)input('challenge_id', 0);
        require_token($pdo, $token);
        $stmt = $pdo->prepare('SELECT * FROM challenges WHERE id = ? AND from_token = ?');
        $stmt->execute([$challengeId, $token]);
        $c = $stmt->fetch(PDO::FETCH_ASSOC);
        if (!$c) json_out(['error' => 'not_found'], 404);
        json_out(['status' => $c['status'], 'game_id' => $c['game_id'] !== null ? (int)$c['game_id'] : null]);
    }

    case 'cancel_challenge': {
        $token = (string)input('token', '');
        $challengeId = (int)input('challenge_id', 0);
        require_token($pdo, $token);
        $pdo->prepare("UPDATE challenges SET status='cancelled' WHERE id = ? AND from_token = ? AND status='pending'")->execute([$challengeId, $token]);
        $pdo->prepare("UPDATE sessions SET status='lobby' WHERE token = ? AND status='waiting'")->execute([$token]);
        json_out(['ok' => true]);
    }

    case 'respond_challenge': {
        $token = (string)input('token', '');
        $challengeId = (int)input('challenge_id', 0);
        $response = (string)input('response', '');
        $session = require_token($pdo, $token);
        $stmt = $pdo->prepare("SELECT * FROM challenges WHERE id = ? AND to_token = ? AND status = 'pending'");
        $stmt->execute([$challengeId, $token]);
        $c = $stmt->fetch(PDO::FETCH_ASSOC);
        if (!$c) json_out(['error' => 'not_found_or_expired'], 404);

        if ($response === 'decline') {
            $pdo->prepare("UPDATE challenges SET status='declined' WHERE id = ?")->execute([$challengeId]);
            $pdo->prepare("UPDATE sessions SET status='lobby' WHERE token = ? AND status='waiting'")->execute([$c['from_token']]);
            json_out(['ok' => true, 'status' => 'declined']);
        }
        if ($response !== 'accept') json_out(['error' => 'invalid_response'], 400);

        $now = time();
        // Aux echecs, les BLANCS commencent toujours, et player1 EST le camp blanc : tout le
        // reste du fichier en depend ($isP1 ? 'white' : 'black'). Le trait initial vaut donc
        // 'p1', sans exception.
        // (Une version anterieure tirait au sort le PREMIER A JOUER, ce qui rendait la partie
        //  incomprehensible : les Noirs pouvaient ouvrir. Ne pas y revenir.)
        $firstTurn = 'p1';

        // En revanche, QUI est player1 se tire au sort. Aucune regle des echecs ne donne une
        // couleur au defiant : en tournoi les couleurs viennent du systeme d'appariement, et
        // dans un match elles sont tirees au sort puis alternees. Donner systematiquement les
        // Blancs a celui qui defie avantageait le defiant, et condamnait un bot — qui ne fait
        // que repondre aux defis — a ne jouer que les Noirs.
        //
        // Echanger les deux joueurs a la creation suffit : le tirage porte sur la couleur
        // sans toucher a la regle « les Blancs commencent », donc sans rouvrir le defaut
        // signale juste au-dessus.
        $defiantABlancs = random_int(0, 1) === 1;
        $tokenBlancs  = $defiantABlancs ? $c['from_token']   : $token;
        $pseudoBlancs = $defiantABlancs ? $c['from_pseudo']  : $session['pseudo'];
        $tokenNoirs   = $defiantABlancs ? $token             : $c['from_token'];
        $pseudoNoirs  = $defiantABlancs ? $session['pseudo'] : $c['from_pseudo'];

        $initialBoard = initialBoard();
        $initialHistory = json_encode([positionKey($initialBoard, $firstTurn, null)]);
        $pdo->prepare(
            "INSERT INTO games (player1, pseudo1, player2, pseudo2, board, en_passant, current_turn, status, position_history, halfmove_clock, updated_at, created_at)
             VALUES (?, ?, ?, ?, ?, NULL, ?, 'playing', ?, 0, ?, ?)"
        )->execute([$tokenBlancs, $pseudoBlancs, $tokenNoirs, $pseudoNoirs, json_encode($initialBoard), $firstTurn, $initialHistory, $now, $now]);
        $gameId = (int)$pdo->lastInsertId();

        $pdo->prepare("UPDATE challenges SET status='accepted', game_id=? WHERE id=?")->execute([$gameId, $challengeId]);
        $pdo->prepare("UPDATE sessions SET status='playing', game_id=? WHERE token IN (?, ?)")->execute([$gameId, $c['from_token'], $token]);
        $pdo->prepare("UPDATE challenges SET status='cancelled' WHERE status='pending' AND (from_token IN (?, ?) OR to_token IN (?, ?)) AND id != ?")
            ->execute([$c['from_token'], $token, $c['from_token'], $token, $challengeId]);

        json_out(['ok' => true, 'status' => 'accepted', 'game_id' => $gameId]);
    }

    case 'game_state': {
        $token = (string)input('token', '');
        $gameId = (int)input('game_id', 0);
        require_token($pdo, $token);
        $pdo->prepare('UPDATE sessions SET last_seen = ? WHERE token = ?')->execute([time(), $token]);

        $stmt = $pdo->prepare('SELECT * FROM games WHERE id = ?');
        $stmt->execute([$gameId]);
        $g = $stmt->fetch(PDO::FETCH_ASSOC);
        if (!$g) json_out(['error' => 'not_found'], 404);
        $isP1 = $g['player1'] === $token;
        $isP2 = $g['player2'] === $token;
        if (!$isP1 && !$isP2) json_out(['error' => 'forbidden'], 403);
        $myColor = $isP1 ? 'p1' : 'p2';

        $history = json_decode($g['position_history'], true) ?: [];
        $lastKey = end($history);
        $occurrences = $lastKey === false ? 0 : count(array_filter($history, function ($k) use ($lastKey) { return $k === $lastKey; }));
        $drawClaimable = ($g['status'] === 'playing') && ($occurrences >= 3 || (int)$g['halfmove_clock'] >= 100);

        json_out([
            'status' => $g['status'],
            'draw_reason' => $g['draw_reason'] ?? null,
            'draw_claimable' => $drawClaimable,
            'my_color' => $myColor,
            // Couleur d'echecs reelle : player1 = Blancs, player2 = Noirs.
            // Le client en a besoin pour orienter l'echiquier et afficher qui joue quoi.
            'my_side' => $isP1 ? 'white' : 'black',
            'opponent_side' => $isP1 ? 'black' : 'white',
            'board' => json_decode($g['board'], true),
            'en_passant_target' => $g['en_passant'] ? json_decode($g['en_passant'], true) : null,
            'current_turn' => $g['current_turn'],
            'pseudo_opponent' => $isP1 ? $g['pseudo2'] : $g['pseudo1'],
        ]);
    }

    case 'move': {
        $token = (string)input('token', '');
        $gameId = (int)input('game_id', 0);
        $moveRaw = (string)input('move', '');
        require_token($pdo, $token);

        $stmt = $pdo->prepare('SELECT * FROM games WHERE id = ?');
        $stmt->execute([$gameId]);
        $g = $stmt->fetch(PDO::FETCH_ASSOC);
        if (!$g) json_out(['error' => 'not_found'], 404);
        if ($g['status'] !== 'playing') json_out(['error' => 'wrong_phase'], 409);

        $isP1 = $g['player1'] === $token;
        $isP2 = $g['player2'] === $token;
        if (!$isP1 && !$isP2) json_out(['error' => 'forbidden'], 403);
        $myColor = $isP1 ? 'p1' : 'p2';
        if ($g['current_turn'] !== $myColor) json_out(['error' => 'not_your_turn'], 409);

        $submitted = json_decode($moveRaw, true);
        if (!is_array($submitted) || !isset($submitted['fromR'], $submitted['fromC'], $submitted['toR'], $submitted['toC'])) {
            json_out(['error' => 'invalid_move'], 400);
        }

        $board = json_decode($g['board'], true);
        $enPassant = $g['en_passant'] ? json_decode($g['en_passant'], true) : null;
        $legal = getAllLegalMoves($board, $myColor, $enPassant);
        $matched = null;
        foreach ($legal as $m) { if (movesMatch($submitted, $m)) { $matched = $m; break; } }
        if ($matched === null) json_out(['error' => 'illegal_move'], 409);

        $movingPiece = $board[$matched['fromR']][$matched['fromC']];
        $wasCaptureOrPawn = ($movingPiece['type'] === 'p')
            || ($board[$matched['toR']][$matched['toC']] !== null)
            || !empty($matched['isEnPassant']);

        $newEnPassant = applyMoveToBoard($board, $matched);

        $opponent = otherOwner($myColor);
        $opponentLegal = getAllLegalMoves($board, $opponent, $newEnPassant);
        $now = time();
        if (count($opponentLegal) === 0) {
            if (isKingInCheck($board, $opponent)) {
                $status = $isP1 ? 'p1_win' : 'p2_win';
            } else {
                $status = 'draw';
            }
            // current_turn passe AUSSI a l'adversaire, meme si la partie est finie : c'est lui
            // qui est mat ou pat, et c'est donc a lui que revient le trait dans la position
            // finale. Sans cette mise a jour, l'etat transmis disait « aux Blancs de jouer »
            // alors que les Noirs venaient d'etre mates — une position incoherente, dont les
            // clients tirent le camp au trait, le roi en echec a surligner, l'evaluation et
            // l'auteur du dernier coup.
            $pdo->prepare('UPDATE games SET board=?, en_passant=?, current_turn=?, status=?, draw_reason=?, updated_at=? WHERE id=?')
                ->execute([json_encode($board), $newEnPassant ? json_encode($newEnPassant) : null, $opponent, $status,
                    $status === 'draw' ? 'pat' : null, $now, $gameId]);
            $pdo->prepare("UPDATE sessions SET status='lobby', game_id=NULL WHERE token IN (?, ?)")->execute([$g['player1'], $g['player2']]);
        } else {
            $halfmoveClock = $wasCaptureOrPawn ? 0 : ((int)$g['halfmove_clock'] + 1);
            $history = json_decode($g['position_history'], true) ?: [];
            $newKey = positionKey($board, $opponent, $newEnPassant);
            $history[] = $newKey;
            $occurrences = count(array_filter($history, function ($k) use ($newKey) { return $k === $newKey; }));

            if ($occurrences >= 5 || $halfmoveClock >= 150) {
                // Meme raison que pour le mat ci-dessus : le trait suit le coup joue, que la
                // partie continue ou non.
                $pdo->prepare('UPDATE games SET board=?, en_passant=?, current_turn=?, status=?, draw_reason=?, position_history=?, halfmove_clock=?, updated_at=? WHERE id=?')
                    ->execute([json_encode($board), $newEnPassant ? json_encode($newEnPassant) : null, $opponent, 'draw',
                        $occurrences >= 5 ? 'auto-repetition' : 'auto-50coups', json_encode($history), $halfmoveClock, $now, $gameId]);
                $pdo->prepare("UPDATE sessions SET status='lobby', game_id=NULL WHERE token IN (?, ?)")->execute([$g['player1'], $g['player2']]);
            } else {
                $pdo->prepare('UPDATE games SET board=?, en_passant=?, current_turn=?, position_history=?, halfmove_clock=?, updated_at=? WHERE id=?')
                    ->execute([json_encode($board), $newEnPassant ? json_encode($newEnPassant) : null, $opponent,
                        json_encode($history), $halfmoveClock, $now, $gameId]);
            }
        }
        json_out(['ok' => true]);
    }

    case 'claim_draw': {
        $token = (string)input('token', '');
        $gameId = (int)input('game_id', 0);
        require_token($pdo, $token);

        $stmt = $pdo->prepare('SELECT * FROM games WHERE id = ?');
        $stmt->execute([$gameId]);
        $g = $stmt->fetch(PDO::FETCH_ASSOC);
        if (!$g) json_out(['error' => 'not_found'], 404);
        if ($g['status'] !== 'playing') json_out(['error' => 'wrong_phase'], 409);
        $isP1 = $g['player1'] === $token;
        $isP2 = $g['player2'] === $token;
        if (!$isP1 && !$isP2) json_out(['error' => 'forbidden'], 403);

        // Nulle reclamable selon les regles FIDE : triple repetition ou 50 coups sans capture/pion.
        // N'importe quel joueur peut la reclamer a tout moment tant que la condition est vraie.
        $history = json_decode($g['position_history'], true) ?: [];
        $lastKey = end($history);
        $occurrences = $lastKey === false ? 0 : count(array_filter($history, function ($k) use ($lastKey) { return $k === $lastKey; }));
        $halfmoveClock = (int)$g['halfmove_clock'];

        if ($occurrences < 3 && $halfmoveClock < 100) {
            json_out(['error' => 'draw_not_claimable'], 409);
        }

        $now = time();
        $pdo->prepare('UPDATE games SET status=?, draw_reason=?, updated_at=? WHERE id=?')
            ->execute(['draw', $occurrences >= 3 ? 'repetition' : '50coups', $now, $gameId]);
        $pdo->prepare("UPDATE sessions SET status='lobby', game_id=NULL WHERE token IN (?, ?)")->execute([$g['player1'], $g['player2']]);
        json_out(['ok' => true]);
    }

    case 'leave_game': {
        $token = (string)input('token', '');
        $gameId = (int)input('game_id', 0);
        require_token($pdo, $token);
        $stmt = $pdo->prepare('SELECT * FROM games WHERE id = ?');
        $stmt->execute([$gameId]);
        $g = $stmt->fetch(PDO::FETCH_ASSOC);
        if ($g && $g['status'] === 'playing') {
            $pdo->prepare("UPDATE games SET status='abandoned', updated_at=? WHERE id=?")->execute([time(), $gameId]);
        }
        if ($g) {
            $pdo->prepare("UPDATE sessions SET status='lobby', game_id=NULL WHERE token IN (?, ?)")->execute([$g['player1'], $g['player2']]);
        } else {
            $pdo->prepare("UPDATE sessions SET status='lobby', game_id=NULL WHERE token = ?")->execute([$token]);
        }
        json_out(['ok' => true]);
    }

    case 'leave': {
        $token = (string)input('token', '');
        $pdo->prepare('DELETE FROM sessions WHERE token = ?')->execute([$token]);
        json_out(['ok' => true]);
    }

    default:
        json_out(['error' => 'unknown_action'], 400);
}
