// node dev_server.mjs [port]: the whole Worker (Race Room, accounts, leaderboards) in Node on 127.0.0.1, for
// trying the website pages without Cloudflare. Storage is in memory (node:sqlite) and gone when it stops.
// The test sign-in is on (DEV_LOGIN), so never expose this beyond your own machine.
// Use it from a locally served page with ?api=http://127.0.0.1:8787 (pages accept that only on localhost).
// `--seed` adds three example riders with Time Attack runs so the leaderboards page has something to show.
import http from 'node:http';
import { DatabaseSync } from 'node:sqlite';
import { randomUUID } from 'node:crypto';
import worker, { Accounts, Boards, RaceRoom } from './worker.js';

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
function context() {
  let alarm = null;
  return { blockConcurrencyWhile: fn => fn(), storage: { sql: sqlStorage(), setAlarm: async t => { alarm = t; }, getAlarm: async () => alarm,
    get: async () => undefined, put: async () => {}, delete: async () => {} } };
}
const env = { DEV_LOGIN: '1', DEV_KEY: 'local-dev-key' };
const bind = object => ({ idFromName: () => 'main', get: () => ({ fetch: request => object.fetch(request) }) });
env.ACCOUNTS = bind(new Accounts(context(), env));
env.BOARDS = bind(new Boards(context(), env));
env.RACE_ROOM = bind(new RaceRoom(context(), env));

async function call(path, { session, token, body, dev } = {}) {
  const headers = { 'CF-Connecting-IP': '127.0.0.' + (1 + Math.floor(Math.random() * 200)) };
  if (session) headers['X-Session'] = session;
  if (token) headers.Authorization = 'Bearer ' + token;
  if (dev) headers['X-Dev-Key'] = dev;
  if (body) headers['Content-Type'] = 'application/json';
  const response = await worker.fetch(new Request('http://local' + path, { method: body ? 'POST' : 'GET', headers, body: body && JSON.stringify(body) }), env);
  return response.json();
}
async function seed() {
  await call('/lb/admin/build', { dev: env.DEV_KEY, body: { version: 'v0.14.0' } });
  const riders = [['ExampleAce', 0, 'board', 5100], ['ExampleBolt', 10, 'skate', 5260], ['ExampleCruz', 6, 'bike', 5400]];
  for (const [name, character, gear_type, base] of riders) {
    const start = await call('/acct/dev-login', { body: { name } });
    const session = (await call('/acct/signup', { body: { ticket: start.signup, username: name, birth: '2000-01-01' } })).session;
    await call('/acct/settings', { session, body: { lbPublic: true } });
    const link = await call('/lb/link/start', { body: { name: 'Example PC', platform: 'windows' } });
    await call('/lb/link/confirm', { session, body: { code: link.code } });
    const token = (await call('/lb/link/poll', { body: { secret: link.secret } })).token;
    for (const track of [1, 2, 9]) for (const ruleset of ['vanilla', 'rebuilt']) {
      const frames = base + track * 37 - (ruleset === 'rebuilt' ? 300 : 0), lap = Math.floor(frames / 3);
      await call('/lb/runs', { token, body: {
        schema: 1, run_id: randomUUID(), build: { version: 'v0.14.0', commit: '', platform: 'windows' }, mode: 'time_attack', ruleset, track,
        character, gear: 0, gear_type, laps: 3, time_frames: frames, laps_frames: [lap, lap, frames - 2 * lap], finished_at: new Date().toISOString(),
        flags: { mods: false, cheats: false, speed_changed: false, savestate: false, deterministic: true },
        options: { ring_cap_999: false, auto_spin: false, boost_hold: ruleset === 'rebuilt', ring_replenish: false, super_classic: false, super_flight: false }
      } });
    }
  }
}

const port = Number(process.argv.find(a => /^\d+$/.test(a))) || 8787;
if (process.argv.includes('--seed')) await seed();
http.createServer(async (req, res) => {
  const chunks = [];
  for await (const chunk of req) chunks.push(chunk);
  const headers = new Headers();
  for (const [key, value] of Object.entries(req.headers)) if (typeof value === 'string') headers.set(key, value);
  headers.set('CF-Connecting-IP', '127.0.0.1');
  const init = { method: req.method, headers };
  if (chunks.length && req.method !== 'GET' && req.method !== 'HEAD') init.body = Buffer.concat(chunks);
  try {
    const response = await worker.fetch(new Request('http://127.0.0.1:' + port + req.url, init), env);
    res.writeHead(response.status, Object.fromEntries(response.headers));
    res.end(Buffer.from(await response.arrayBuffer()));
  } catch (error) {
    console.error(error);
    res.writeHead(500).end('{"error":"dev server"}');
  }
}).listen(port, '127.0.0.1', () => console.log('Worker on http://127.0.0.1:' + port + ' (in memory, test sign-in on)'));
