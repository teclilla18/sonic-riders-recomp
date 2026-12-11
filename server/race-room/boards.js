// Time-trial leaderboards (Durable Object `Boards`, SQLite storage). Routes under /lb/:
//
//   game      POST /lb/link/start, POST /lb/link/poll        link this game to a Riders account with a short code
//             POST /lb/runs  (Authorization: Bearer <device token>)   upload one finished Time Attack run
//   website   POST /lb/link/confirm, GET /lb/mine, POST /lb/device/remove, POST /lb/forget-me   (signed in)
//   public    GET /lb/tracks, GET /lb/track/<id>, GET /lb/player/<username>
//   Game Dev  /lb/admin/*  (header X-Dev-Key)
//   Worker    /lb/internal/rider, /lb/internal/forget   (called by the Accounts object, never from outside)
//
// A board is one track with one ruleset ('vanilla' = original rules, 'rebuilt' = Riders Rebuilt options on).
// A rider's place on a board is their fastest counted run there; the character and gear-type filters use the
// same personal-best rows. Only riders who switched on "Show me on the leaderboards" appear to anyone else.
// The run rules live in run_rules.js. Secret: DISCORD_PB_WEBHOOK_URL (personal-best posts; optional).

import { HttpError, fail } from './media.js';
import { checkRun, bestRun, withRanks, formatTime, trackName, framesToMs, COUNTED, TRACKS, CHARACTERS, GEAR_TYPES,
  RULESETS, PLATFORMS } from './run_rules.js';

const MINUTE = 60 * 1000, HOUR = 60 * MINUTE, DAY = 24 * HOUR;
const CODE_LIFE = 10 * MINUTE;
const CODE_LETTERS = 'ABCDEFGHJKMNPQRSTUVWXYZ23456789'; // no 0/O, 1/I/L
const CODE_LENGTH = 6;
const MAX_DEVICES = 8;
const UPLOADS_PER_HOUR = 60;
const RUNS_KEPT = 400;              // per rider: older runs that are not a personal best are dropped
const PAGE = 50, PAGE_MAX = 100;
const ANNOUNCE_GAP = 20 * 1000;     // between Discord batches
const ANNOUNCE_BATCH = 3;           // posts per batch (well under Discord's webhook limit)
const ANNOUNCE_LIFE = DAY;
const ANNOUNCE_TRIES = 5;
const SITE = 'https://teclilla18.github.io/sonic-riders-recomp/';
// A game version with a published GitHub release of the same name (tag vX.Y.Z) is approved by itself on its first
// upload: no Game Dev step after a release. Other versions (test builds such as v0.13.6-2-g5f2a0f18) still wait.
// A version GitHub does not know is asked about again after RELEASE_RECHECK. LB_AUTO_APPROVE=0 turns it off.
const RELEASES_API = 'https://api.github.com/repos/teclilla18/sonic-riders-recomp/releases/tags/';
const RELEASE_RECHECK = 10 * MINUTE;
const COUNTED_SQL = COUNTED.map(s => "'" + s + "'").join(', ');

function hex(buffer) {
  return Array.from(new Uint8Array(buffer), b => b.toString(16).padStart(2, '0')).join('');
}
async function sha256(data) {
  return hex(await crypto.subtle.digest('SHA-256', typeof data === 'string' ? new TextEncoder().encode(data) : data));
}
function randomToken(bytes = 32) {
  const raw = crypto.getRandomValues(new Uint8Array(bytes));
  return btoa(String.fromCharCode(...raw)).replace(/\+/g, '-').replace(/\//g, '_').replace(/=+$/, '');
}
function randomCode() {
  const raw = crypto.getRandomValues(new Uint8Array(CODE_LENGTH));
  return Array.from(raw, b => CODE_LETTERS[b % CODE_LETTERS.length]).join('');
}
function sameSecret(a, b) {
  if (!a || !b || a.length !== b.length) return false;
  let diff = 0;
  for (let i = 0; i < a.length; i++) diff |= a.charCodeAt(i) ^ b.charCodeAt(i);
  return diff === 0;
}
function cleanLabel(raw, fallback) {
  const text = String(raw ?? '').replace(/[^\x20-\x7E]/g, '').replace(/[<>&"'`]/g, '').trim().slice(0, 32);
  return text || fallback;
}
// The signed-in rider, as the Worker passes it along (only the Worker can set this header).
export function riderHeader(account) {
  return encodeURIComponent(JSON.stringify(account));
}

export class Boards {
  constructor(ctx, env) {
    this.ctx = ctx;
    this.env = env;
    this.sql = ctx.storage.sql;
    this.hits = new Map();
    this.releaseChecked = new Map(); // version -> when GitHub was last asked
    this.sql.exec(`
      CREATE TABLE IF NOT EXISTS riders (user_id TEXT PRIMARY KEY, username TEXT NOT NULL, ukey TEXT NOT NULL,
        avatar TEXT NOT NULL DEFAULT '', pic INTEGER NOT NULL DEFAULT 0, public INTEGER NOT NULL DEFAULT 0,
        discord INTEGER NOT NULL DEFAULT 0, updated INTEGER NOT NULL);
      CREATE INDEX IF NOT EXISTS riders_ukey ON riders (ukey);
      CREATE TABLE IF NOT EXISTS runs (id INTEGER PRIMARY KEY AUTOINCREMENT, user_id TEXT NOT NULL,
        run_uuid TEXT NOT NULL UNIQUE, track INTEGER NOT NULL, character INTEGER NOT NULL, gear INTEGER NOT NULL,
        gtype TEXT NOT NULL, ruleset TEXT NOT NULL, mode TEXT NOT NULL, time_frames INTEGER NOT NULL,
        laps_json TEXT NOT NULL, build TEXT NOT NULL, commit_id TEXT NOT NULL, platform TEXT NOT NULL,
        flags_json TEXT NOT NULL, options_json TEXT NOT NULL, status TEXT NOT NULL, reason TEXT NOT NULL DEFAULT '',
        finished_at INTEGER NOT NULL, uploaded_at INTEGER NOT NULL);
      CREATE INDEX IF NOT EXISTS runs_user ON runs (user_id, id);
      CREATE INDEX IF NOT EXISTS runs_build ON runs (build, status);
      CREATE TABLE IF NOT EXISTS pbs (user_id TEXT NOT NULL, track INTEGER NOT NULL, ruleset TEXT NOT NULL,
        character INTEGER NOT NULL, gtype TEXT NOT NULL, run_id INTEGER NOT NULL, time_frames INTEGER NOT NULL,
        finished_at INTEGER NOT NULL, PRIMARY KEY (user_id, track, ruleset, character, gtype));
      CREATE INDEX IF NOT EXISTS pbs_board ON pbs (track, ruleset, time_frames);
      CREATE TABLE IF NOT EXISTS inputs (run_id INTEGER PRIMARY KEY, data BLOB NOT NULL, sha256 TEXT NOT NULL,
        frames INTEGER NOT NULL);
      CREATE TABLE IF NOT EXISTS devices (hash TEXT PRIMARY KEY, user_id TEXT NOT NULL, name TEXT NOT NULL,
        platform TEXT NOT NULL, created INTEGER NOT NULL, seen INTEGER NOT NULL);
      CREATE TABLE IF NOT EXISTS link_codes (code TEXT PRIMARY KEY, secret_hash TEXT NOT NULL UNIQUE, user_id TEXT,
        name TEXT NOT NULL, platform TEXT NOT NULL, expires INTEGER NOT NULL);
      CREATE TABLE IF NOT EXISTS builds (version TEXT PRIMARY KEY, allowed INTEGER NOT NULL, added INTEGER NOT NULL);
      CREATE TABLE IF NOT EXISTS min_times (track INTEGER NOT NULL, ruleset TEXT NOT NULL, min_frames INTEGER NOT NULL,
        PRIMARY KEY (track, ruleset));
      CREATE TABLE IF NOT EXISTS announce_queue (id INTEGER PRIMARY KEY AUTOINCREMENT, run_id INTEGER NOT NULL,
        kind TEXT NOT NULL, created INTEGER NOT NULL, tries INTEGER NOT NULL DEFAULT 0);
      CREATE TABLE IF NOT EXISTS upload_counts (user_id TEXT NOT NULL, win INTEGER NOT NULL, n INTEGER NOT NULL,
        PRIMARY KEY (user_id, win));
    `);
  }

  rows(query, ...args) { return [...this.sql.exec(query, ...args)]; }
  one(query, ...args) { return this.rows(query, ...args)[0] || null; }

  limit(key, count, windowMs, message) {
    const now = Date.now();
    const list = (this.hits.get(key) || []).filter(t => now - t < windowMs);
    if (list.length >= count) fail(429, message);
    list.push(now);
    this.hits.set(key, list);
    if (this.hits.size > 5000) this.hits.clear();
  }

  async fetch(request) {
    try {
      return await this.route(request);
    } catch (error) {
      const status = error instanceof HttpError ? error.status : 500;
      if (status === 500) console.error(error);
      return Response.json({ error: status === 500 ? 'The leaderboards had a problem. Try again.' : error.message }, { status });
    }
  }

  async route(request) {
    const url = new URL(request.url);
    const path = url.pathname.replace(/\/+$/, '').replace(/^\/lb/, '') || '/';
    const get = request.method === 'GET';
    const ip = (await sha256('ip:' + (request.headers.get('CF-Connecting-IP') || '?'))).slice(0, 24);
    let body = {};
    if (!get) {
      const text = await request.text();
      if (text.length > 600 * 1024) fail(413, 'That is too big.');
      try { body = text ? JSON.parse(text) : {}; } catch { fail(400, 'That could not be read.'); }
      if (body === null || typeof body !== 'object' || Array.isArray(body)) fail(400, 'That could not be read.');
    }
    let m;

    // Only the Accounts object calls these (the Worker never forwards /lb/internal from outside).
    if (!get && path === '/internal/rider') { this.saveRider(body); return Response.json({ ok: true }); }
    if (!get && path === '/internal/forget') { this.forget(String(body.id || ''), true); return Response.json({ ok: true }); }

    // Public reads
    if (get && path === '/tracks') return Response.json(this.tracksView());
    if (get && (m = path.match(/^\/track\/(\d{1,2})$/))) return Response.json(this.trackView(Number(m[1]), url.searchParams));
    if (get && (m = path.match(/^\/player\/([A-Za-z0-9_]{3,16})$/))) return Response.json(this.playerView(m[1]));

    // The game
    if (!get && path === '/link/start') {
      this.limit('link:' + ip, 6, 10 * MINUTE, 'Too many link codes. Wait a few minutes.');
      return Response.json(await this.linkStart(body));
    }
    if (!get && path === '/link/poll') {
      this.limit('poll:' + ip, 150, 10 * MINUTE, 'Slow down a little.');
      return Response.json(await this.linkPoll(body));
    }
    if (!get && path === '/runs') return Response.json(await this.upload(request, body));

    // The Game Dev
    if (path.startsWith('/admin/')) {
      if (!sameSecret(request.headers.get('X-Dev-Key') || '', this.env.DEV_KEY || '')) fail(403, 'That is for the Game Dev.');
      return Response.json(this.admin(path.slice(7), get, body, url.searchParams));
    }

    // Everything below needs a signed-in rider (the Worker checked the session and passes the account along).
    const me = this.signedIn(request);
    if (!me) fail(401, 'Sign in again.');
    if (!get) this.limit('user:' + me.user_id, 30, MINUTE, 'Slow down a little.');
    if (get && path === '/mine') return Response.json(this.mineView(me));
    if (!get && path === '/link/confirm') return Response.json(this.linkConfirm(me, body));
    if (!get && path === '/device/remove') {
      this.sql.exec('DELETE FROM devices WHERE user_id = ? AND substr(hash, 1, 12) = ?', me.user_id, String(body.id || ''));
      return Response.json(this.mineView(me));
    }
    if (!get && path === '/forget-me') {
      if (String(body.confirm ?? '').toLowerCase() !== me.ukey) fail(400, 'Type your username to confirm.');
      this.forget(me.user_id, false);
      return Response.json(this.mineView(me));
    }
    fail(404, 'Not found.');
  }

  // ---- riders (a small copy of what the boards need from the account: name, picture, the two opt-ins) ----

  saveRider(account) {
    const id = String(account?.id || '');
    if (!/^[0-9a-f]{8,64}$/.test(id) || typeof account.username !== 'string') fail(400, 'Bad rider.');
    const wasDiscord = this.one('SELECT discord FROM riders WHERE user_id = ?', id)?.discord;
    this.sql.exec(`INSERT INTO riders (user_id, username, ukey, avatar, pic, public, discord, updated) VALUES (?, ?, ?, ?, ?, ?, ?, ?)
      ON CONFLICT (user_id) DO UPDATE SET username = excluded.username, ukey = excluded.ukey, avatar = excluded.avatar,
        pic = excluded.pic, public = excluded.public, discord = excluded.discord, updated = excluded.updated`,
      id, account.username, account.username.toLowerCase(), String(account.avatar || ''), Number(account.pic) || 0,
      account.lbPublic ? 1 : 0, account.lbPublic && account.lbDiscord ? 1 : 0, Date.now());
    // Switching the Discord posts off also drops posts that were still waiting.
    if (wasDiscord && !(account.lbPublic && account.lbDiscord)) {
      this.sql.exec('DELETE FROM announce_queue WHERE run_id IN (SELECT id FROM runs WHERE user_id = ?)', id);
    }
    return this.one('SELECT * FROM riders WHERE user_id = ?', id);
  }

  signedIn(request) {
    const raw = request.headers.get('X-LB-Account');
    if (!raw) return null;
    let account;
    try { account = JSON.parse(decodeURIComponent(raw)); } catch { return null; }
    return account && account.id ? this.saveRider(account) : null;
  }

  card(rider) {
    const out = { username: rider.username, avatar: rider.avatar };
    if (rider.pic) out.pic = '/acct/pic/' + rider.user_id + '?v=' + rider.pic;
    return out;
  }

  // Delete my data: runs, personal bests, input logs, linked games, waiting posts. `all` also drops the rider row.
  forget(userId, all) {
    if (!userId) return;
    for (const q of ['DELETE FROM announce_queue WHERE run_id IN (SELECT id FROM runs WHERE user_id = ?)',
      'DELETE FROM inputs WHERE run_id IN (SELECT id FROM runs WHERE user_id = ?)', 'DELETE FROM runs WHERE user_id = ?',
      'DELETE FROM pbs WHERE user_id = ?', 'DELETE FROM devices WHERE user_id = ?', 'DELETE FROM link_codes WHERE user_id = ?',
      'DELETE FROM upload_counts WHERE user_id = ?']) this.sql.exec(q, userId);
    if (all) this.sql.exec('DELETE FROM riders WHERE user_id = ?', userId);
  }

  // ---- linking a game to an account ----

  async linkStart(body) {
    const now = Date.now();
    this.sql.exec('DELETE FROM link_codes WHERE expires < ?', now);
    if (this.one('SELECT COUNT(*) AS n FROM link_codes').n > 2000) fail(503, 'Linking is busy. Try again in a few minutes.');
    const platform = PLATFORMS.includes(body.platform) ? body.platform : 'windows';
    const secret = randomToken();
    let code;
    do { code = randomCode(); } while (this.one('SELECT 1 AS x FROM link_codes WHERE code = ?', code));
    this.sql.exec('INSERT INTO link_codes (code, secret_hash, user_id, name, platform, expires) VALUES (?, ?, NULL, ?, ?, ?)',
      code, await sha256(secret), cleanLabel(body.name, 'My ' + platform + ' game'), platform, now + CODE_LIFE);
    return { code, secret, expires_in: CODE_LIFE / 1000, page: SITE + 'leaderboards.html#link' };
  }

  linkConfirm(me, body) {
    this.limit('confirm:' + me.user_id, 8, 10 * MINUTE, 'Too many tries. Wait a few minutes, then make a new code in the game.');
    const code = String(body.code ?? '').toUpperCase().replace(/[^A-Z0-9]/g, '');
    const row = this.one('SELECT * FROM link_codes WHERE code = ? AND expires > ?', code, Date.now());
    if (!row || row.user_id) fail(404, 'That code is not right, or it ran out. Make a new one in the game.');
    if (this.one('SELECT COUNT(*) AS n FROM devices WHERE user_id = ?', me.user_id).n >= MAX_DEVICES) {
      fail(409, 'You linked ' + MAX_DEVICES + ' games already. Remove one first.');
    }
    this.sql.exec('UPDATE link_codes SET user_id = ? WHERE code = ?', me.user_id, code);
    return { ok: true, name: row.name, platform: row.platform };
  }

  async linkPoll(body) {
    const secret = String(body.secret ?? '');
    if (!/^[A-Za-z0-9_-]{20,80}$/.test(secret)) fail(400, 'Bad link request.');
    const row = this.one('SELECT * FROM link_codes WHERE secret_hash = ?', await sha256(secret));
    if (!row || row.expires < Date.now()) fail(404, 'The code ran out. Make a new one.');
    if (!row.user_id) return { pending: true };
    const rider = this.one('SELECT * FROM riders WHERE user_id = ?', row.user_id);
    const token = randomToken();
    const now = Date.now();
    this.sql.exec('INSERT INTO devices (hash, user_id, name, platform, created, seen) VALUES (?, ?, ?, ?, ?, ?)',
      await sha256(token), row.user_id, row.name, row.platform, now, now);
    this.sql.exec('DELETE FROM link_codes WHERE code = ?', row.code);
    return { token, username: rider?.username || '' };
  }

  // ---- uploads ----

  async upload(request, record) {
    const auth = request.headers.get('Authorization') || '';
    const token = auth.startsWith('Bearer ') ? auth.slice(7) : '';
    if (!/^[A-Za-z0-9_-]{20,80}$/.test(token)) fail(401, 'This game is not linked to an account.');
    const hash = await sha256(token);
    const device = this.one('SELECT * FROM devices WHERE hash = ?', hash);
    const rider = device && this.one('SELECT * FROM riders WHERE user_id = ?', device.user_id);
    if (!rider) fail(401, 'This game is not linked to an account any more. Link it again.');
    const now = Date.now();
    this.sql.exec('UPDATE devices SET seen = ? WHERE hash = ?', now, hash);

    // The same run again (the game retries until it gets an answer): give the first answer back.
    const uuid = typeof record.run_id === 'string' ? record.run_id : '';
    const before = this.one('SELECT * FROM runs WHERE run_uuid = ?', uuid);
    if (before) {
      if (before.user_id !== rider.user_id) fail(409, 'That run was uploaded already.');
      return this.uploadAnswer(before, rider, false, false);
    }

    const win = Math.floor(now / HOUR);
    this.sql.exec('DELETE FROM upload_counts WHERE win < ?', win - 1);
    const count = this.one('SELECT n FROM upload_counts WHERE user_id = ? AND win = ?', rider.user_id, win)?.n || 0;
    if (count >= UPLOADS_PER_HOUR) fail(429, 'Too many uploads this hour. The game will try again later.');
    this.sql.exec('INSERT INTO upload_counts (user_id, win, n) VALUES (?, ?, 1) ON CONFLICT (user_id, win) DO UPDATE SET n = n + 1', rider.user_id, win);

    const builds = new Map(this.rows('SELECT version, allowed FROM builds').map(b => [b.version, Boolean(b.allowed)]));
    await this.approveIfReleased(String(record?.build?.version ?? ''), builds);
    const minFrames = this.one('SELECT min_frames FROM min_times WHERE track = ? AND ruleset = ?',
      Number(record.track) || 0, String(record.ruleset))?.min_frames || 0;
    const checked = checkRun(record, { now, builds, minFrames });
    if (checked.error) fail(422, checked.error);
    const run = checked.run;

    let inputBytes = null;
    if (run.input && checked.status !== 'rejected') {
      try { inputBytes = Uint8Array.from(atob(run.input.data), c => c.charCodeAt(0)); } catch { fail(422, 'The input log is not valid.'); }
      if (await sha256(inputBytes) !== run.input.sha256) fail(422, 'The input log was damaged on the way. The game will send it again.');
    }

    const oldBest = this.overallBest(rider.user_id, run.track, run.ruleset);
    const oldTop = this.boardRows(run.track, run.ruleset)[0] || null;
    this.sql.exec(`INSERT INTO runs (user_id, run_uuid, track, character, gear, gtype, ruleset, mode, time_frames, laps_json,
        build, commit_id, platform, flags_json, options_json, status, reason, finished_at, uploaded_at)
      VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)`,
      rider.user_id, run.run_uuid, run.track, run.character, run.gear, run.gtype, run.ruleset, run.mode, run.time_frames,
      JSON.stringify(run.laps), run.build, run.commit, run.platform, JSON.stringify(run.flags), JSON.stringify(run.options),
      checked.status, checked.reason, run.finished_at, now);
    const row = this.one('SELECT * FROM runs WHERE run_uuid = ?', run.run_uuid);
    if (inputBytes) {
      this.sql.exec('INSERT OR REPLACE INTO inputs (run_id, data, sha256, frames) VALUES (?, ?, ?, ?)', row.id,
        inputBytes.buffer.slice(inputBytes.byteOffset, inputBytes.byteOffset + inputBytes.byteLength), run.input.sha256, run.input.frames);
    }
    this.rebuildPb(rider.user_id, run.track, run.ruleset, run.character, run.gtype);
    this.trimRuns(rider.user_id);

    // A new personal best on the whole board (any character, any gear) is what gets announced.
    const newBest = this.overallBest(rider.user_id, run.track, run.ruleset);
    const isPb = Boolean(newBest && newBest.run_id === row.id && (!oldBest || newBest.time_frames < oldBest.time_frames));
    const isRecord = isPb && Boolean(rider.public) && (!oldTop || row.time_frames < oldTop.time_frames);
    if (isPb && rider.public && rider.discord) {
      this.sql.exec('INSERT INTO announce_queue (run_id, kind, created) VALUES (?, ?, ?)', row.id, isRecord ? 'record' : 'pb', now);
      await this.wake(1000);
    }
    return this.uploadAnswer(row, rider, isPb, isRecord);
  }

  // Allow or refuse a game version; runs of that version that were waiting follow. Returns how many changed.
  setBuild(version, allowed) {
    this.sql.exec('INSERT INTO builds (version, allowed, added) VALUES (?, ?, ?) ON CONFLICT (version) DO UPDATE SET allowed = excluded.allowed',
      version, allowed ? 1 : 0, Date.now());
    const waiting = this.rows("SELECT * FROM runs WHERE build = ? AND status = 'pending_review'", version);
    for (const run of waiting) this.setStatus(run, allowed ? 'auto_accepted' : 'rejected', allowed ? '' : 'Runs from game version ' + version + ' are not accepted.');
    return waiting.length;
  }

  async approveIfReleased(version, builds) {
    if (builds.has(version) || !/^v\d+\.\d+\.\d+$/.test(version) || this.env.LB_AUTO_APPROVE === '0') return;
    const now = Date.now();
    if (now - (this.releaseChecked.get(version) || 0) < RELEASE_RECHECK) return;
    this.releaseChecked.set(version, now);
    if (this.releaseChecked.size > 200) this.releaseChecked.clear();
    let release = null;
    try {
      const response = await (this.env.FETCH || fetch)(RELEASES_API + version, {
        headers: { Accept: 'application/vnd.github+json', 'User-Agent': 'riders-rebuilt-race-room' } });
      if (response.ok) release = await response.json();
    } catch { return; } // GitHub unreachable: the run waits, the next upload asks again after RELEASE_RECHECK
    if (!release || release.draft || release.tag_name !== version) return;
    if (this.one('SELECT 1 AS x FROM builds WHERE version = ?', version)) return; // decided meanwhile
    this.setBuild(version, true);
    builds.set(version, true);
  }

  uploadAnswer(row, rider, isPb, isRecord) {
    const counted = COUNTED.includes(row.status);
    return {
      ok: true, status: row.status, reason: row.reason, time: formatTime(row.time_frames), pb: isPb, record: isRecord,
      rank: counted && rider.public ? this.rankOf(rider.user_id, row.track, row.ruleset) : null, public: Boolean(rider.public)
    };
  }

  // One personal-best row per rider, track, ruleset, character and gear type: the fastest counted run.
  rebuildPb(userId, track, ruleset, character, gtype) {
    const key = [userId, track, ruleset, character, gtype];
    const runs = this.rows('SELECT * FROM runs WHERE user_id = ? AND track = ? AND ruleset = ? AND character = ? AND gtype = ?', ...key);
    const best = bestRun(runs);
    if (best) {
      this.sql.exec(`INSERT INTO pbs (user_id, track, ruleset, character, gtype, run_id, time_frames, finished_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?)
        ON CONFLICT (user_id, track, ruleset, character, gtype) DO UPDATE SET run_id = excluded.run_id,
          time_frames = excluded.time_frames, finished_at = excluded.finished_at`, ...key, best.id, best.time_frames, best.finished_at);
    } else {
      this.sql.exec('DELETE FROM pbs WHERE user_id = ? AND track = ? AND ruleset = ? AND character = ? AND gtype = ?', ...key);
    }
    // Input logs are kept for the personal best and for runs still waiting for review, nothing else.
    for (const run of runs) {
      if (run.status !== 'pending_review' && (!best || run.id !== best.id)) this.sql.exec('DELETE FROM inputs WHERE run_id = ?', run.id);
    }
  }

  trimRuns(userId) {
    this.sql.exec(`DELETE FROM runs WHERE user_id = ?1 AND id NOT IN (SELECT run_id FROM pbs WHERE user_id = ?1)
      AND status != 'pending_review' AND id NOT IN (SELECT id FROM runs WHERE user_id = ?1 ORDER BY id DESC LIMIT ?2)`, userId, RUNS_KEPT);
  }

  // ---- boards ----

  // Fastest first, one row per public rider, with the optional character / gear-type filter.
  boardRows(track, ruleset, character = null, gtype = null) {
    const where = ['p.track = ?', 'p.ruleset = ?', 'r.public = 1'];
    const args = [track, ruleset];
    if (character !== null) { where.push('p.character = ?'); args.push(character); }
    if (gtype !== null) { where.push('p.gtype = ?'); args.push(gtype); }
    const rows = this.rows(`SELECT p.*, r.username, r.avatar, r.pic FROM pbs p JOIN riders r ON r.user_id = p.user_id
      WHERE ${where.join(' AND ')} ORDER BY p.time_frames, p.finished_at`, ...args);
    const seen = new Set();
    return rows.filter(row => !seen.has(row.user_id) && seen.add(row.user_id));
  }

  overallBest(userId, track, ruleset) {
    return this.one('SELECT * FROM pbs WHERE user_id = ? AND track = ? AND ruleset = ? ORDER BY time_frames, finished_at LIMIT 1', userId, track, ruleset);
  }

  // A rider's place among public riders. A rider who is not public sees where they would stand.
  rankOf(userId, track, ruleset) {
    const mine = this.overallBest(userId, track, ruleset);
    if (!mine) return null;
    const faster = this.boardRows(track, ruleset).filter(row => row.user_id !== userId && row.time_frames < mine.time_frames).length;
    return faster + 1;
  }

  entry(row) {
    const run = this.one('SELECT * FROM runs WHERE id = ?', row.run_id);
    return {
      rank: row.rank, rider: this.card(row), time_frames: row.time_frames, time_ms: framesToMs(row.time_frames),
      time: formatTime(row.time_frames), laps: JSON.parse(run.laps_json).map(formatTime), character: run.character,
      gear: run.gear, gear_type: run.gtype, platform: run.platform, build: run.build, date: run.finished_at,
      verified: run.status === 'verified'
    };
  }

  tracksView() {
    const boards = [];
    for (const track of TRACKS) {
      const item = { id: track.id, name: track.name };
      for (const ruleset of RULESETS) {
        const rows = this.boardRows(track.id, ruleset);
        item[ruleset] = { riders: rows.length, best: rows[0] ? { rider: this.card(rows[0]), time: formatTime(rows[0].time_frames) } : null };
      }
      boards.push(item);
    }
    return { tracks: boards, characters: CHARACTERS, gear_types: GEAR_TYPES, rulesets: RULESETS };
  }

  trackView(track, params) {
    if (!TRACKS.some(t => t.id === track)) fail(404, 'No such track.');
    const ruleset = RULESETS.includes(params.get('ruleset')) ? params.get('ruleset') : 'vanilla';
    const c = params.get('character'), g = params.get('gear_type');
    const character = c !== null && /^\d{1,2}$/.test(c) && Number(c) < CHARACTERS.length ? Number(c) : null;
    const gtype = GEAR_TYPES.includes(g) ? g : null;
    const limit = Math.min(PAGE_MAX, Math.max(1, Number(params.get('limit')) || PAGE));
    const offset = Math.max(0, Number(params.get('offset')) || 0);
    const ranked = withRanks(this.boardRows(track, ruleset, character, gtype));
    return {
      track: { id: track, name: trackName(track) }, ruleset, character, gear_type: gtype, total: ranked.length, offset,
      rows: ranked.slice(offset, offset + limit).map(row => this.entry(row))
    };
  }

  playerView(name) {
    const rider = this.one('SELECT * FROM riders WHERE ukey = ? AND public = 1', name.toLowerCase());
    if (!rider) fail(404, 'No rider with that name is on the leaderboards.');
    return { rider: this.card(rider), bests: this.bestsOf(rider) };
  }

  bestsOf(rider) {
    const out = [];
    for (const track of TRACKS) for (const ruleset of RULESETS) {
      const best = this.overallBest(rider.user_id, track.id, ruleset);
      if (!best) continue;
      out.push({ track: { id: track.id, name: track.name }, ruleset,
        ...this.entry({ ...best, ...rider, rank: this.rankOf(rider.user_id, track.id, ruleset) }) });
    }
    return out;
  }

  mineView(me) {
    const runs = this.rows('SELECT * FROM runs WHERE user_id = ? ORDER BY id DESC LIMIT 50', me.user_id).map(run => ({
      track: { id: run.track, name: trackName(run.track) }, ruleset: run.ruleset, time: formatTime(run.time_frames),
      character: run.character, gear: run.gear, gear_type: run.gtype, platform: run.platform, build: run.build,
      status: run.status, reason: run.reason, date: run.finished_at
    }));
    const devices = this.rows('SELECT * FROM devices WHERE user_id = ? ORDER BY created DESC', me.user_id).map(d => ({
      id: d.hash.slice(0, 12), name: d.name, platform: d.platform, created: d.created, seen: d.seen
    }));
    return { rider: this.card(me), public: Boolean(me.public), discord: Boolean(me.discord), bests: this.bestsOf(me), runs, devices,
      total_runs: this.one('SELECT COUNT(*) AS n FROM runs WHERE user_id = ?', me.user_id).n };
  }

  // ---- Game Dev tools ----

  admin(path, get, body, params) {
    if (get && path === 'pending') {
      return { runs: this.rows(`SELECT u.id, u.track, u.ruleset, u.time_frames, u.build, u.platform, u.reason, u.uploaded_at, r.username
        FROM runs u LEFT JOIN riders r ON r.user_id = u.user_id WHERE u.status = 'pending_review' ORDER BY u.id LIMIT 200`)
        .map(run => ({ ...run, time: formatTime(run.time_frames), track_name: trackName(run.track) })),
        builds: this.rows('SELECT * FROM builds ORDER BY added DESC'), min_times: this.rows('SELECT * FROM min_times') };
    }
    if (get && path === 'input') {
      const row = this.one('SELECT * FROM inputs WHERE run_id = ?', Number(params.get('run')) || 0);
      if (!row) fail(404, 'No input log is kept for that run.');
      const bytes = new Uint8Array(row.data);
      let text = '';
      for (let i = 0; i < bytes.length; i += 0x8000) text += String.fromCharCode(...bytes.subarray(i, i + 0x8000));
      return { format: 'SRINPUT1', encoding: 'deflate+base64', frames: row.frames, sha256: row.sha256, data: btoa(text) };
    }
    if (!get && path === 'build') {
      // Allow or refuse a game version. Runs of that version that were waiting follow the decision.
      const version = String(body.version ?? '');
      if (!/^[A-Za-z0-9._+-]{1,48}$/.test(version)) fail(400, 'Bad version.');
      if (body.remove) {
        this.sql.exec('DELETE FROM builds WHERE version = ?', version);
        return { ok: true };
      }
      return { ok: true, changed: this.setBuild(version, body.allowed !== false) };
    }
    if (!get && path === 'min-time') {
      const track = Number(body.track), frames = Number(body.min_frames);
      if (!TRACKS.some(t => t.id === track) || !RULESETS.includes(body.ruleset) || !Number.isInteger(frames) || frames < 0) fail(400, 'Bad minimum.');
      this.sql.exec('INSERT OR REPLACE INTO min_times (track, ruleset, min_frames) VALUES (?, ?, ?)', track, body.ruleset, frames);
      return { ok: true };
    }
    if (!get && path === 'run') {
      const run = this.one('SELECT * FROM runs WHERE id = ?', Number(body.id) || 0);
      if (!run) fail(404, 'No such run.');
      if (!['auto_accepted', 'verified', 'rejected', 'pending_review'].includes(body.status)) fail(400, 'Bad status.');
      this.setStatus(run, body.status, body.status === 'rejected' ? cleanLabel(body.reason, 'Removed by the Game Dev.') : '');
      return { ok: true };
    }
    fail(404, 'Not found.');
  }

  setStatus(run, status, reason) {
    this.sql.exec('UPDATE runs SET status = ?, reason = ? WHERE id = ?', status, reason, run.id);
    if (!COUNTED.includes(status)) this.sql.exec('DELETE FROM announce_queue WHERE run_id = ?', run.id);
    this.rebuildPb(run.user_id, run.track, run.ruleset, run.character, run.gtype);
  }

  // ---- Discord personal-best posts (a queue, sent a few at a time by the object's alarm) ----

  async wake(delay) {
    if (!this.ctx.storage.setAlarm) return;
    const current = await this.ctx.storage.getAlarm();
    if (current === null || current === undefined) await this.ctx.storage.setAlarm(Date.now() + delay);
  }

  async alarm() {
    const now = Date.now();
    this.sql.exec('DELETE FROM announce_queue WHERE created < ? OR tries >= ?', now - ANNOUNCE_LIFE, ANNOUNCE_TRIES);
    const hook = this.env.DISCORD_PB_WEBHOOK_URL || '';
    if (!/^https:\/\/(discord|discordapp)\.com\/api\/webhooks\//.test(hook)) {
      this.sql.exec('DELETE FROM announce_queue'); // no webhook set: nothing is posted, nothing piles up
      return;
    }
    let wait = ANNOUNCE_GAP;
    for (const item of this.rows('SELECT * FROM announce_queue ORDER BY id LIMIT ?', ANNOUNCE_BATCH)) {
      const post = this.announcement(item);
      if (!post) { this.sql.exec('DELETE FROM announce_queue WHERE id = ?', item.id); continue; }
      let response = null;
      try {
        response = await (this.env.FETCH || fetch)(hook, { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(post) });
      } catch { /* network trouble: try again next time */ }
      if (response && response.ok) { this.sql.exec('DELETE FROM announce_queue WHERE id = ?', item.id); continue; }
      this.sql.exec('UPDATE announce_queue SET tries = tries + 1 WHERE id = ?', item.id);
      if (response && response.status === 429) wait = Math.max(wait, (Number(response.headers.get('Retry-After')) || 30) * 1000);
      else if (response && response.status >= 400 && response.status < 500) this.sql.exec('DELETE FROM announce_queue WHERE id = ?', item.id);
      break;
    }
    if (this.one('SELECT COUNT(*) AS n FROM announce_queue').n) await this.ctx.storage.setAlarm(Date.now() + wait);
  }

  // The Discord message for one queued run, or null when it should no longer be posted (the rider opted out,
  // the run was removed, or a faster run replaced it).
  announcement(item) {
    const run = this.one('SELECT * FROM runs WHERE id = ?', item.run_id);
    const rider = run && this.one('SELECT * FROM riders WHERE user_id = ?', run.user_id);
    if (!run || !rider || !rider.public || !rider.discord || !COUNTED.includes(run.status)) return null;
    const best = this.overallBest(run.user_id, run.track, run.ruleset);
    if (!best || best.run_id !== run.id) return null;
    const rank = this.rankOf(run.user_id, run.track, run.ruleset);
    const record = item.kind === 'record' && rank === 1;
    const board = trackName(run.track) + (run.ruleset === 'rebuilt' ? ' (Rebuilt rules)' : '');
    const link = SITE + 'leaderboards.html?track=' + run.track + (run.ruleset === 'rebuilt' ? '&ruleset=rebuilt' : '');
    const who = CHARACTERS[run.character] + ' · ' + run.gtype;
    const embed = record
      ? { title: '🏆 New track record: ' + board, description: '**' + rider.username + '** set **' + formatTime(run.time_frames) + '**',
          color: 0xffd23f, url: link, fields: [
            { name: 'Laps', value: JSON.parse(run.laps_json).map(formatTime).join(' · '), inline: false },
            { name: 'Rider', value: who, inline: true }, { name: 'Played on', value: run.platform, inline: true }] }
      : { description: '🏁 **' + rider.username + '** set a new personal best on **' + board + '**: **' + formatTime(run.time_frames) +
          '** (#' + rank + ', ' + who + ')', color: 0x3fe3ff, url: link };
    return { embeds: [embed], allowed_mentions: { parse: [] } };
  }
}
