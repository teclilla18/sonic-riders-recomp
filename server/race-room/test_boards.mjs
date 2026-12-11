// node test_boards.mjs: time-trial leaderboards. Run rules, personal bests and ranks, linking a game, privacy
// opt-ins, delete my data, the upload limit, Game Dev tools and the Discord post queue, through the Worker's
// own routes. Durable Objects run in Node with node:sqlite standing in for Cloudflare's SQLite storage.
import assert from 'node:assert/strict';
import { DatabaseSync } from 'node:sqlite';
import { createHash, randomUUID } from 'node:crypto';
import worker, { Accounts, Boards } from './worker.js';
import { checkRun, bestRun, withRanks, formatTime, framesToMs, TRACKS } from './run_rules.js';

function sqlStorage() {
  const db = new DatabaseSync(':memory:');
  return {
    exec(query, ...args) {
      const statements = query.split(';').map(s => s.trim()).filter(Boolean);
      if (statements.length > 1) { db.exec(query); return [][Symbol.iterator](); }
      const statement = db.prepare(query);
      if (/^\s*(SELECT|WITH)/i.test(query)) return statement.all(...args)[Symbol.iterator]();
      statement.run(...args.map(a => a instanceof ArrayBuffer ? new Uint8Array(a) : a));
      return [][Symbol.iterator]();
    }
  };
}

// ---------- the rules, directly ----------

const NOW = Date.UTC(2026, 11, 20, 18, 0, 0);
function record(over = {}) {
  const base = {
    schema: 1, run_id: randomUUID(), build: { version: 'v0.14.0', commit: 'abc1234', net_compat: 21, platform: 'windows' },
    game: { disc: 'GXEE8P', edition: 'retail' }, mode: 'time_attack', ruleset: 'vanilla', track: 1, character: 0, gear: 0,
    gear_type: 'board', laps: 3, time_frames: 5423, time_ms: 90383, laps_frames: [1830, 1801, 1792],
    finished_at: new Date(NOW - 60000).toISOString(),
    flags: { mods: false, cheats: false, speed_changed: false, savestate: false, deterministic: true, texture_pack: false },
    options: { ring_cap_999: false, auto_spin: false, boost_hold: false, ring_replenish: false, super_classic: false, super_flight: false }
  };
  const out = { ...base, ...over };
  if (over.flags) out.flags = { ...base.flags, ...over.flags };
  if (over.options) out.options = { ...base.options, ...over.options };
  if (over.time_frames && !over.laps_frames) {
    const lap = Math.floor(over.time_frames / 3);
    out.laps_frames = [lap, lap, over.time_frames - 2 * lap];
    out.time_ms = framesToMs(over.time_frames);
  }
  return out;
}
const allowed = { now: NOW, builds: new Map([['v0.14.0', true], ['v0.1.0', false]]) };

assert.equal(formatTime(5423), '1:30.38');
assert.equal(formatTime(3600), '1:00.00');
assert.equal(formatTime(12313), '3:25.21');           // cut off like the game's clock, not rounded to .22
assert.equal(formatTime(3599), '0:59.98');
assert.equal(framesToMs(5423), 90383);
assert.equal(checkRun(record(), allowed).status, 'auto_accepted');
assert.equal(checkRun(record(), allowed).run.time_ms, 90383);
// Broken records are refused outright.
for (const [over, words] of [
  [{ schema: 2 }, /Update the game/], [{ run_id: 'nope' }, /valid id/], [{ mode: 'free_race' }, /Time Attack/],
  [{ track: 15 }, /track/], [{ track: 99 }, /track/], [{ character: 40 }, /character/], [{ gear: -1 }, /gear/],
  [{ gear_type: 'plane' }, /gear type/], [{ laps: 1 }, /3-lap/], [{ laps_frames: [1830, 1801, 1700] }, /add up/],
  [{ laps_frames: [5423, 0, 0] }, /lap times/], [{ time_ms: 80000 }, /milliseconds/], [{ time_frames: 1.5 }, /time/],
  [{ build: { version: 'bad version!', platform: 'windows' } }, /version/], [{ build: { version: 'v1', platform: 'toaster' } }, /platform/],
  [{ finished_at: new Date(NOW + 3600000).toISOString() }, /future/], [{ finished_at: new Date(NOW - 200 * 86400000).toISOString() }, /too old/],
  [{ finished_at: 'yesterday' }, /date/], [{ ruleset: 'rebuilt' }, /ruleset/], [{ options: { auto_spin: true } }, /ruleset/],
  [{ flags: { mods: 'no' } }, /flags/], [{ input: { format: 'SRINPUT1', encoding: 'deflate+base64', frames: 10, sha256: 'a'.repeat(64), data: 'AAAA' } }, /shorter/],
  [{ input: { format: 'OTHER', encoding: 'deflate+base64', frames: 6000, sha256: 'a'.repeat(64), data: 'AAAA' } }, /input log/]
]) {
  const result = checkRun(record(over), allowed);
  assert.match(result.error || '', words, JSON.stringify(over));
}
assert.ok(checkRun(null, allowed).error);
assert.ok(checkRun([], allowed).error);
// Well-formed but not counted: stored as rejected, with words the player can read.
for (const [over, words] of [
  [{ flags: { mods: true } }, /mod/], [{ flags: { cheats: true } }, /cheat/], [{ flags: { speed_changed: true } }, /speed/],
  [{ flags: { savestate: true } }, /save state/], [{ flags: { deterministic: false } }, /fixed-timing/],
  [{ time_frames: 600 }, /faster than/], [{ build: { version: 'v0.1.0', platform: 'windows' } }, /not accepted/]
]) {
  const result = checkRun(record(over), allowed);
  assert.equal(result.status, 'rejected', JSON.stringify(over));
  assert.match(result.reason, words);
}
assert.equal(checkRun(record({ time_frames: 4000 }), { ...allowed, minFrames: 4500 }).status, 'rejected');
assert.equal(checkRun(record({ build: { version: 'v9.9.9', platform: 'linux' } }), allowed).status, 'pending_review');
assert.equal(checkRun(record({ ruleset: 'rebuilt', options: { boost_hold: true } }), allowed).status, 'auto_accepted');
// Personal best and ranks.
assert.equal(bestRun([{ id: 1, status: 'rejected', time_frames: 100, finished_at: 1 }, { id: 2, status: 'auto_accepted', time_frames: 300, finished_at: 5 },
  { id: 3, status: 'verified', time_frames: 300, finished_at: 2 }, { id: 4, status: 'pending_review', time_frames: 200, finished_at: 1 }]).id, 3);
assert.equal(bestRun([{ status: 'rejected', time_frames: 1 }]), null);
assert.deepEqual(withRanks([{ time_frames: 10 }, { time_frames: 20 }, { time_frames: 20 }, { time_frames: 30 }]).map(r => r.rank), [1, 2, 2, 4]);
assert.equal(TRACKS.length, 15);

// ---------- the server, through the Worker ----------

const posts = [];
let hookStatus = 204;
const githubAsks = [], releases = { 'v0.13.7': 'published', 'v0.13.9': 'draft' };
let githubDown = false;
let alarmAt = null;
const env = {
  DEV_LOGIN: '1', DEV_KEY: 'dev-test-key', DISCORD_PB_WEBHOOK_URL: 'https://discord.com/api/webhooks/1/test',
  FETCH: async (url, init) => {
    if (url.startsWith('https://api.github.com/')) {  // GitHub's release-by-tag API, as far as the Boards object reads it
      githubAsks.push(url);
      if (githubDown) throw new Error('offline');
      const tag = decodeURIComponent(url.split('/').pop()), release = releases[tag];
      return release ? Response.json({ tag_name: tag, draft: release === 'draft' }) : new Response('{"message":"Not Found"}', { status: 404 });
    }
    posts.push(JSON.parse(init.body)); return new Response(null, { status: hookStatus });
  }
};
const boards = new Boards({ storage: { sql: sqlStorage(), setAlarm: async t => { alarmAt = t; }, getAlarm: async () => alarmAt } }, env);
const accounts = new Accounts({ storage: { sql: sqlStorage() } }, env);
const binding = object => ({ idFromName: () => 'main', get: () => ({ fetch: request => object.fetch(request) }) });
env.ACCOUNTS = binding(accounts);
env.BOARDS = binding(boards);
async function runAlarm() { alarmAt = null; await boards.alarm(); }

let ip = 1;
async function call(path, { session, token, body, dev, post } = {}) {
  const headers = { 'CF-Connecting-IP': '10.1.' + (ip >> 8) + '.' + (ip++ & 255), Origin: 'https://teclilla18.github.io' };
  if (session) headers['X-Session'] = session;
  if (token) headers.Authorization = 'Bearer ' + token;
  if (dev) headers['X-Dev-Key'] = dev;
  if (body) headers['Content-Type'] = 'application/json';
  const response = await worker.fetch(new Request('https://api.test' + path, {
    method: body || post ? 'POST' : 'GET', headers, body: body && JSON.stringify(body)
  }), env);
  return { status: response.status, data: await response.json() };
}
async function signUp(name, birth = '2000-01-01') {
  const start = await call('/acct/dev-login', { body: { name } });
  const done = await call('/acct/signup', { body: { ticket: start.data.signup, username: name, birth } });
  assert.equal(done.status, 200, JSON.stringify(done.data));
  return done.data.session;
}
async function linkGame(session, name = 'Test PC') {
  const start = await call('/lb/link/start', { body: { name, platform: 'windows' } });
  assert.equal(start.status, 200);
  assert.match(start.data.code, /^[A-Z2-9]{6}$/);
  assert.equal((await call('/lb/link/poll', { body: { secret: start.data.secret } })).data.pending, true);
  const confirm = await call('/lb/link/confirm', { session, body: { code: start.data.code.toLowerCase() } });
  assert.equal(confirm.status, 200, JSON.stringify(confirm.data));
  const done = await call('/lb/link/poll', { body: { secret: start.data.secret } });
  assert.ok(done.data.token);
  // The code is used up.
  assert.equal((await call('/lb/link/poll', { body: { secret: start.data.secret } })).status, 404);
  return done.data.token;
}
const fresh = over => record({ finished_at: new Date(Date.now() - 60000).toISOString(), ...over });
const upload = (token, over) => call('/lb/runs', { token, body: fresh(over) });

// Internal routes are closed from outside; the Worker's own header can't be forged.
assert.equal((await call('/lb/internal/rider', { body: { id: 'abcdef012345', username: 'Hacker', lbPublic: true } })).status, 404);
assert.equal((await call('/lb/internal/forget', { body: { id: 'abcdef012345' } })).status, 404);
const forged = await worker.fetch(new Request('https://api.test/lb/mine', { headers: { 'X-LB-Account': encodeURIComponent('{"id":"abcdef012345","username":"Hacker"}') } }), env);
assert.equal(forged.status, 401);
assert.equal((await call('/lb/mine')).status, 401);
assert.equal((await call('/lb/admin/pending')).status, 403);
assert.equal((await call('/lb/admin/pending', { dev: 'wrong-key-12' })).status, 403);

const sonic = await signUp('Sonic'), tails = await signUp('Tails'), knux = await signUp('Knuckles');
// Both opt-ins start off.
const me0 = await call('/acct/me', { session: sonic });
assert.equal(me0.data.user.lbPublic, false);
assert.equal(me0.data.user.lbDiscord, false);

// Linking
assert.equal((await call('/lb/link/confirm', { session: sonic, body: { code: 'ZZZZZZ' } })).status, 404);
assert.equal((await call('/lb/link/confirm', { body: { code: 'ZZZZZZ' } })).status, 401);
const sonicPc = await linkGame(sonic, 'Sonic PC <b>');
const tailsPc = await linkGame(tails);
const knuxPc = await linkGame(knux);
const mine0 = await call('/lb/mine', { session: sonic });
assert.equal(mine0.data.devices.length, 1);
assert.equal(mine0.data.devices[0].name, 'Sonic PC b');
assert.equal(mine0.data.public, false);

// Uploads need a linked game.
assert.equal((await call('/lb/runs', { body: fresh() })).status, 401);
assert.equal((await call('/lb/runs', { token: 'x'.repeat(43), body: fresh() })).status, 401);
// An unknown game version waits for the Game Dev; approving the version counts the waiting runs.
const first = await upload(sonicPc, { time_frames: 6000 });
assert.equal(first.data.status, 'pending_review');
assert.equal(first.data.pb, false);
assert.equal((await call('/lb/admin/pending', { dev: 'dev-test-key' })).data.runs.length, 1);
assert.equal((await call('/lb/admin/build', { dev: 'dev-test-key', body: { version: 'v0.14.0' } })).data.changed, 1);
assert.equal((await call('/lb/admin/pending', { dev: 'dev-test-key' })).data.runs.length, 0);

// Nobody is public yet: the board is empty, and nothing was posted.
assert.equal((await call('/lb/track/1')).data.total, 0);
assert.equal((await call('/lb/player/Sonic')).status, 404);
await runAlarm();
assert.equal(posts.length, 0);

// Opting in. Discord posts need the public switch too.
await call('/acct/settings', { session: tails, body: { lbDiscord: true } });
assert.equal((await call('/acct/me', { session: tails })).data.user.lbDiscord, false);
for (const session of [sonic, tails]) await call('/acct/settings', { session, body: { lbPublic: true, lbDiscord: true } });
assert.equal((await call('/acct/me', { session: sonic })).data.user.lbDiscord, true);
let board = (await call('/lb/track/1')).data;
assert.equal(board.total, 1);
assert.equal(board.rows[0].rider.username, 'Sonic');
assert.equal(board.rows[0].time, '1:40.00');
assert.deepEqual(board.rows[0].laps, ['0:33.33', '0:33.33', '0:33.33']);

// A faster run is a new personal best and the track record; a slower one is neither.
const pb = await upload(sonicPc, { time_frames: 5400 });
assert.deepEqual([pb.data.status, pb.data.pb, pb.data.record, pb.data.rank], ['auto_accepted', true, true, 1]);
const slow = await upload(sonicPc, { time_frames: 5800 });
assert.deepEqual([slow.data.pb, slow.data.record, slow.data.rank], [false, false, 1]);
// The same run sent twice (a retry) is stored once.
const again = fresh({ time_frames: 5500 });
assert.equal((await call('/lb/runs', { token: sonicPc, body: again })).status, 200);
assert.equal((await call('/lb/runs', { token: sonicPc, body: again })).status, 200);
assert.equal((await call('/lb/runs', { token: tailsPc, body: again })).status, 409);
assert.equal((await call('/lb/mine', { session: sonic })).data.total_runs, 4);
// Tails is slower: rank 2, a personal best, not a record. Knuckles is faster than both but private.
const t1 = await upload(tailsPc, { time_frames: 5500, character: 1 });
assert.deepEqual([t1.data.pb, t1.data.record, t1.data.rank], [true, false, 2]);
const k1 = await upload(knuxPc, { time_frames: 5000, character: 2, gear_type: 'bike', gear: 30 });
assert.deepEqual([k1.data.pb, k1.data.record, k1.data.rank, k1.data.public], [true, false, null, false]);
board = (await call('/lb/track/1')).data;
assert.deepEqual(board.rows.map(r => [r.rank, r.rider.username, r.time]), [[1, 'Sonic', '1:30.00'], [2, 'Tails', '1:31.66']]);
assert.equal((await call('/lb/mine', { session: knux })).data.bests[0].rank, 1); // where Knuckles would stand
assert.equal((await call('/lb/player/Knuckles')).status, 404);
// Equal times share a rank.
await upload(tailsPc, { time_frames: 5400, character: 1 });
assert.deepEqual((await call('/lb/track/1')).data.rows.map(r => r.rank), [1, 1]);
// Filters: by character and by gear type, from the same personal bests.
await upload(sonicPc, { time_frames: 5600, character: 4, gear_type: 'skate', gear: 36 });
assert.deepEqual((await call('/lb/track/1?character=4')).data.rows.map(r => [r.rider.username, r.time]), [['Sonic', '1:33.33']]);
assert.deepEqual((await call('/lb/track/1?gear_type=skate')).data.rows.map(r => r.rider.username), ['Sonic']);
assert.equal((await call('/lb/track/1?gear_type=bike')).data.total, 0);
assert.equal((await call('/lb/track/1?character=1')).data.rows[0].rider.username, 'Tails');
// The Rebuilt board is separate.
const rb = await upload(sonicPc, { time_frames: 4800, ruleset: 'rebuilt', options: { boost_hold: true } });
assert.deepEqual([rb.data.pb, rb.data.record], [true, true]);
assert.equal((await call('/lb/track/1?ruleset=rebuilt')).data.rows[0].time, '1:20.00');
assert.equal((await call('/lb/track/1')).data.rows[0].time, '1:30.00');
assert.equal((await call('/lb/track/15')).status, 404);
const index = (await call('/lb/tracks')).data;
assert.equal(index.tracks[0].vanilla.riders, 2);
assert.equal(index.tracks[0].rebuilt.best.rider.username, 'Sonic');
assert.equal(index.tracks[1].vanilla.best, null);
const profile = (await call('/lb/player/sonic')).data;
assert.deepEqual(profile.bests.map(b => [b.track.id, b.ruleset, b.rank]), [[1, 'vanilla', 1], [1, 'rebuilt', 1]]);

// Rejected runs are kept with the reason, and never count.
const modded = await upload(sonicPc, { time_frames: 3000, flags: { mods: true } });
assert.equal(modded.data.status, 'rejected');
assert.match(modded.data.reason, /mod/);
assert.equal((await call('/lb/track/1')).data.rows[0].time, '1:30.00');
assert.equal((await call('/lb/runs', { token: sonicPc, body: fresh({ laps: 5 }) })).status, 422);
assert.equal((await call('/lb/mine', { session: sonic })).data.runs[0].status, 'rejected');

// Input logs: checked against their hash, kept only for the personal best.
const bytes = Buffer.from('compressed input log stand-in '.repeat(20));
const input = { format: 'SRINPUT1', encoding: 'deflate+base64', frames: 6100, sha256: createHash('sha256').update(bytes).digest('hex'), data: bytes.toString('base64') };
assert.equal((await upload(sonicPc, { time_frames: 5300, input: { ...input, sha256: 'b'.repeat(64) } })).status, 422);
const withLog = await upload(sonicPc, { time_frames: 5300, input });
assert.equal(withLog.data.pb, true);
const kept = boards.one('SELECT run_id FROM inputs');
const log = await call('/lb/admin/input?run=' + kept.run_id, { dev: 'dev-test-key' });
assert.equal(log.data.data, input.data);
await upload(sonicPc, { time_frames: 5350, input });               // slower: its log is not kept
assert.equal(boards.one('SELECT COUNT(*) AS n FROM inputs').n, 1);
await upload(sonicPc, { time_frames: 5200, input });               // faster: the old log goes, the new one stays
assert.equal(boards.one('SELECT COUNT(*) AS n FROM inputs').n, 1);
assert.notEqual(boards.one('SELECT run_id FROM inputs').run_id, kept.run_id);

// The Game Dev removes a run: the personal best falls back to the next fastest counted run.
const top = boards.one("SELECT id FROM runs WHERE time_frames = 5200");
await call('/lb/admin/run', { dev: 'dev-test-key', body: { id: top.id, status: 'rejected', reason: 'Cut through a wall' } });
assert.equal((await call('/lb/track/1')).data.rows[0].time, '1:28.33');
assert.equal((await call('/lb/mine', { session: sonic })).data.runs.find(r => r.reason === 'Cut through a wall').status, 'rejected');
// A minimum time for a board, and a refused game version.
await call('/lb/admin/min-time', { dev: 'dev-test-key', body: { track: 2, ruleset: 'vanilla', min_frames: 4000 } });
assert.equal((await upload(sonicPc, { track: 2, time_frames: 3900 })).data.status, 'rejected');
assert.equal((await upload(sonicPc, { track: 2, time_frames: 4100 })).data.status, 'auto_accepted');
await call('/lb/admin/build', { dev: 'dev-test-key', body: { version: 'v0.13.0', allowed: false } });
assert.equal((await upload(sonicPc, { build: { version: 'v0.13.0', platform: 'windows' } })).data.status, 'rejected');

// Discord: a few posts per alarm, newest state only, never for riders who did not opt in.
await runAlarm();
assert.ok(posts.length >= 1 && posts.length <= 3, 'at most three posts per batch');
while (alarmAt !== null) await runAlarm();
const text = JSON.stringify(posts);
assert.match(text, /New track record: Metal City/);
assert.match(text, /Tails.* personal best/);
assert.doesNotMatch(text, /Knuckles/);
assert.doesNotMatch(text, /1:26\.66/);                       // the removed 5200 run was never announced
assert.ok(posts.every(p => p.allowed_mentions.parse.length === 0));
// Discord says "slow down": the post stays queued and is sent later.
posts.length = 0;
hookStatus = 429;
assert.equal((await upload(tailsPc, { time_frames: 5250, character: 1 })).data.pb, true);
await runAlarm();
assert.equal(boards.one('SELECT COUNT(*) AS n FROM announce_queue').n, 1);
assert.notEqual(alarmAt, null);
hookStatus = 204;
posts.length = 0;
await runAlarm();
assert.equal(boards.one('SELECT COUNT(*) AS n FROM announce_queue').n, 0);
assert.match(JSON.stringify(posts), /Tails/);
// Switching the Discord posts off drops what was waiting.
await upload(tailsPc, { time_frames: 5240, character: 1 });
await call('/acct/settings', { session: tails, body: { lbDiscord: false } });
assert.equal(boards.one('SELECT COUNT(*) AS n FROM announce_queue').n, 0);
// No webhook set: nothing is posted and nothing piles up.
const hook = env.DISCORD_PB_WEBHOOK_URL;
env.DISCORD_PB_WEBHOOK_URL = '';
posts.length = 0;
await upload(sonicPc, { time_frames: 5100 });
await runAlarm();
assert.equal(posts.length, 0);
assert.equal(boards.one('SELECT COUNT(*) AS n FROM announce_queue').n, 0);
env.DISCORD_PB_WEBHOOK_URL = hook;

// A rename and going private reach the boards.
await call('/acct/settings', { session: tails, body: { username: 'Miles' } });
assert.ok((await call('/lb/track/1')).data.rows.some(r => r.rider.username === 'Miles'));
await call('/acct/settings', { session: tails, body: { lbPublic: false } });
assert.deepEqual((await call('/lb/track/1')).data.rows.map(r => r.rider.username), ['Sonic']);
assert.equal((await call('/lb/player/Miles')).status, 404);
assert.equal((await call('/lb/mine', { session: tails })).data.bests.length, 1); // still theirs, in private

// Removing a linked game stops its uploads.
const device = (await call('/lb/mine', { session: knux })).data.devices[0];
assert.equal((await call('/lb/device/remove', { session: knux, body: { id: device.id } })).data.devices.length, 0);
assert.equal((await upload(knuxPc, { time_frames: 4990, character: 2 })).status, 401);

// Delete my leaderboard data (the account stays).
assert.equal((await call('/lb/forget-me', { session: tails, body: { confirm: 'nope' } })).status, 400);
const gone = await call('/lb/forget-me', { session: tails, body: { confirm: 'Miles' } });
assert.deepEqual([gone.data.total_runs, gone.data.devices.length, gone.data.bests.length], [0, 0, 0]);
assert.equal((await upload(tailsPc, { time_frames: 5000 })).status, 401);
assert.equal((await call('/acct/me', { session: tails })).status, 200);
// Deleting the account deletes the runs, the linked games and the rider.
const sonicId = boards.one("SELECT user_id FROM riders WHERE username = 'Sonic'").user_id;
assert.equal((await call('/acct/delete', { session: sonic, body: { confirm: 'Sonic' } })).status, 200);
for (const table of ['runs', 'pbs', 'devices', 'riders']) {
  assert.equal(boards.one(`SELECT COUNT(*) AS n FROM ${table} WHERE user_id = ?`, sonicId).n, 0, table);
}
assert.equal(boards.one('SELECT COUNT(*) AS n FROM inputs').n, 0);
assert.equal((await call('/lb/track/1')).data.total, 0);
assert.equal((await upload(sonicPc, { time_frames: 5000 })).status, 401);

// The upload limit survives a restart of the object (it is kept in storage, not in memory).
const amy = await signUp('Amy');
const amyPc = await linkGame(amy);
for (let i = 0; i < 60; i++) assert.equal((await upload(amyPc, { time_frames: 9000 - i })).status, 200);
assert.equal((await upload(amyPc, { time_frames: 8000 })).status, 429);
boards.hits.clear();
assert.equal((await upload(amyPc, { time_frames: 8000 })).status, 429);
// Too many link codes from one place.
let limited = 0;
for (let i = 0; i < 8; i++) {
  const r = await boards.fetch(new Request('https://api.test/lb/link/start', { method: 'POST', headers: { 'CF-Connecting-IP': '10.9.9.9' }, body: '{}' }));
  if (r.status === 429) limited++;
}
assert.equal(limited, 2);

// A version with a published GitHub release is approved by itself on its first upload.
boards.hits.clear();
const rouge = await signUp('Rouge'), rougePc = await linkGame(rouge, 'Rouge PC');
const asksBefore = githubAsks.length;
const released = await upload(rougePc, { time_frames: 7000, build: { version: 'v0.13.7', platform: 'windows' } });
assert.equal(released.data.status, 'auto_accepted', JSON.stringify(released.data));
assert.equal(githubAsks.length, asksBefore + 1);
assert.equal((await upload(rougePc, { time_frames: 6900, build: { version: 'v0.13.7', platform: 'windows' } })).data.status, 'auto_accepted');
assert.equal(githubAsks.length, asksBefore + 1);                         // now on the list: GitHub is not asked again
// A draft release, a test build and an unknown version wait; GitHub is asked once per version per ten minutes.
assert.equal((await upload(rougePc, { time_frames: 6800, build: { version: 'v0.13.9', platform: 'windows' } })).data.status, 'pending_review');
assert.equal((await upload(rougePc, { time_frames: 6800, build: { version: 'v0.13.7-2-g5f2a0f18', platform: 'windows' } })).data.status, 'pending_review');
assert.equal(githubAsks.length, asksBefore + 2);                         // the test build is never looked up
githubDown = true;
assert.equal((await upload(rougePc, { time_frames: 6700, build: { version: 'v0.15.0', platform: 'windows' } })).data.status, 'pending_review');
assert.equal((await upload(rougePc, { time_frames: 6600, build: { version: 'v0.15.0', platform: 'windows' } })).data.status, 'pending_review');
assert.equal(githubAsks.length, asksBefore + 3);
githubDown = false;
// After ten minutes it asks again; the release now exists, and the waiting run is accepted with it.
releases['v0.15.0'] = 'published';
boards.releaseChecked.set('v0.15.0', Date.now() - 11 * 60 * 1000);
assert.equal((await upload(rougePc, { time_frames: 6500, build: { version: 'v0.15.0', platform: 'windows' } })).data.status, 'auto_accepted');
assert.equal((await call('/lb/admin/pending', { dev: 'dev-test-key' })).data.runs.filter(r => r.build === 'v0.15.0').length, 0);
// A version the Game Dev refused stays refused, release or not.
await call('/lb/admin/build', { dev: 'dev-test-key', body: { version: 'v0.13.7', allowed: false } });
assert.equal((await upload(rougePc, { time_frames: 6400, build: { version: 'v0.13.7', platform: 'windows' } })).data.status, 'rejected');

console.log('Leaderboards: run rules, linking, personal bests, ranks, filters, privacy, deletion, limits, Game Dev tools and Discord posts passed.');
