// node test_accounts.mjs: accounts, friends, direct messages, reactions, and the Race Room reactions/account names.
// Runs the Durable Objects in Node with node:sqlite standing in for Cloudflare's SQLite storage.
import assert from 'node:assert/strict';
import { DatabaseSync } from 'node:sqlite';
import { Accounts, ageBand, checkUsername } from './accounts.js';
import { RaceRoom } from './worker.js';
import { checkEmoji, toggleReaction } from './media.js';

function sqlStorage() {
  const db = new DatabaseSync(':memory:');
  return {
    exec(query, ...args) {
      const statements = query.split(';').map(s => s.trim()).filter(Boolean);
      if (statements.length > 1) { db.exec(query); return [][Symbol.iterator](); }
      const statement = db.prepare(query);
      if (/^\s*(SELECT|WITH)/i.test(query)) return statement.all(...args)[Symbol.iterator]();
      statement.run(...args);
      return [][Symbol.iterator]();
    }
  };
}

const env = { DEV_LOGIN: '1', DEV_KEY: 'dev-test-key' };
const accounts = new Accounts({ storage: { sql: sqlStorage() } }, env);
let ip = 1;
async function call(path, { session, body, headers = {} } = {}) {
  const h = { 'CF-Connecting-IP': '10.0.0.' + (ip++ % 250), ...headers };
  if (session) h['X-Session'] = session;
  if (body) h['Content-Type'] = 'application/json';
  const response = await accounts.fetch(new Request('https://api.test/acct' + path, {
    method: body ? 'POST' : 'GET', headers: h, body: body && JSON.stringify(body)
  }));
  return { status: response.status, data: await response.json() };
}
async function signUp(name, birth = '2000-01-01') {
  const start = await call('/dev-login', { body: { name } });
  assert.equal(start.status, 200);
  assert.ok(start.data.signup);
  const done = await call('/signup', { body: { ticket: start.data.signup, username: name, birth } });
  assert.equal(done.status, 200, JSON.stringify(done.data));
  return done.data.session;
}

// Rules
assert.equal(checkUsername('ab').error !== undefined, true);
assert.equal(checkUsername('Sonic_Fan99').name, 'Sonic_Fan99');
assert.ok(checkUsername('GameDev').error);
assert.equal(checkUsername('GameDev', true).name, 'GameDev');
assert.match(checkUsername('Game Dev', true).error, /spaces/);
assert.ok(checkUsername('admin<x>', true).error);
assert.ok(ageBand('2020-01-01').error);
assert.equal(ageBand('2012-06-01', new Date(Date.UTC(2026, 11, 5))).band, '13-15');
assert.equal(ageBand('1990-02-30').error !== undefined, true);
assert.equal(checkEmoji('🔥'), '🔥');
assert.equal(checkEmoji('👍🏽'), '👍🏽');
assert.equal(checkEmoji('🏳️‍🌈'), '🏳️‍🌈');
assert.equal(checkEmoji('🇯🇵'), '🇯🇵');
assert.equal(checkEmoji('🔥🔥'), null);
assert.equal(checkEmoji('a'), null);
assert.equal(checkEmoji('<b>'), null);
const re = toggleReaction({}, '🔥', 'x');
assert.deepEqual(toggleReaction(re, '🔥', 'x'), {});

// Config and sign-up
assert.equal((await call('/config')).data.test, true);
const sonic = await signUp('Sonic');
const tails = await signUp('Tails');
const knux = await signUp('Knuckles');
assert.equal((await call('/me', { session: sonic })).data.user.username, 'Sonic');
// Same identity signs back in instead of signing up again.
assert.ok((await call('/dev-login', { body: { name: 'sonic' } })).data.session);
// Reserved names: refused, but allowed with the Game Dev key.
const gd = await call('/dev-login', { body: { name: 'Owner' } });
assert.equal((await call('/signup', { body: { ticket: gd.data.signup, username: 'GameDev', birth: '1990-01-01' } })).status, 400);
assert.equal((await call('/signup', { body: { ticket: gd.data.signup, username: 'GameDev', birth: '1990-01-01' }, headers: { 'X-Dev-Key': 'wrong-key-123' } })).status, 400);
assert.equal((await call('/signup', { body: { ticket: gd.data.signup, username: 'GameDev', birth: '1990-01-01' }, headers: { 'X-Dev-Key': 'dev-test-key' } })).status, 200);
// Taken username, under 13, bad ticket.
const again = await call('/dev-login', { body: { name: 'Other' } });
assert.equal((await call('/signup', { body: { ticket: again.data.signup, username: 'SONIC', birth: '2000-01-01' } })).status, 409);
assert.equal((await call('/signup', { body: { ticket: again.data.signup, username: 'Kid', birth: '2019-01-01' } })).status, 400);
assert.equal((await call('/signup', { body: { ticket: 'x'.repeat(30), username: 'Nope', birth: '2000-01-01' } })).status, 400);
assert.equal((await call('/me')).status, 401);
assert.equal((await call('/me', { session: 'a'.repeat(43) })).status, 401);

// Email code (test mode hands the code back instead of mailing it).
const mail = await call('/email/start', { body: { email: 'Amy@Example.com' } });
assert.match(mail.data.testCode, /^\d{6}$/);
assert.equal((await call('/email/verify', { body: { email: 'amy@example.com', code: '000000' === mail.data.testCode ? '111111' : '000000' } })).status, 400);
const verified = await call('/email/verify', { body: { email: 'amy@example.com', code: mail.data.testCode } });
assert.ok(verified.data.signup);
assert.equal((await call('/email/verify', { body: { email: 'amy@example.com', code: mail.data.testCode } })).status, 400);

// Friends
assert.equal((await call('/friends/request', { session: sonic, body: { username: 'sonic' } })).status, 400);
assert.equal((await call('/friends/request', { session: sonic, body: { username: 'nobody' } })).status, 404);
let view = await call('/friends/request', { session: sonic, body: { username: 'tails' } });
assert.equal(view.data.outgoing[0].username, 'Tails');
assert.equal((await call('/me', { session: tails })).data.incoming[0].username, 'Sonic');
// Messaging before accepting is refused.
assert.equal((await call('/dm/Tails', { session: sonic, body: { text: 'hi' } })).status, 403);
view = await call('/friends/accept', { session: tails, body: { username: 'Sonic' } });
assert.equal(view.data.friends[0].username, 'Sonic');
assert.equal(view.data.friends[0].online, true);
// A request back to someone who already asked you makes you friends at once.
await call('/friends/request', { session: knux, body: { username: 'Sonic' } });
view = await call('/friends/request', { session: sonic, body: { username: 'Knuckles' } });
assert.equal(view.data.friends.length, 2);

// Direct messages, reactions, unread counts
let dm = await call('/dm/Tails', { session: sonic, body: { text: 'Race me at Metal City!' } });
assert.equal(dm.status, 200);
assert.equal(dm.data.messages[0].mine, true);
assert.equal((await call('/me', { session: tails })).data.friends.find(f => f.username === 'Sonic').unread, 1);
dm = await call('/dm/Sonic', { session: tails });
assert.equal(dm.data.messages[0].mine, false);
assert.equal((await call('/me', { session: tails })).data.friends.find(f => f.username === 'Sonic').unread, 0);
const msgId = dm.data.messages[0].id;
let react = await call('/dm-react', { session: tails, body: { id: msgId, emoji: '🔥' } });
assert.deepEqual(react.data.reactions, [{ e: '🔥', n: 1, mine: true }]);
assert.equal((await call('/dm-react', { session: knux, body: { id: msgId, emoji: '🔥' } })).status, 404);
assert.equal((await call('/dm-react', { session: tails, body: { id: msgId, emoji: 'lol' } })).status, 400);
dm = await call('/dm/Tails', { session: sonic });
assert.deepEqual(dm.data.messages[0].reactions, [{ e: '🔥', n: 1, mine: false }]);
// Links: refused for new accounts.
assert.equal((await call('/dm/Tails', { session: sonic, body: { text: 'see example.com' } })).status, 400);
// Stickers need GIPHY set up.
assert.equal((await call('/dm/Tails', { session: sonic, body: { sticker: 'abcdef123' } })).status, 503);
// Delete own only.
assert.equal((await call('/dm-delete', { session: tails, body: { id: msgId } })).status, 403);

// Block: friendship ends, messages refused, requests refused.
await call('/friends/block', { session: tails, body: { username: 'Sonic' } });
assert.equal((await call('/dm/Tails', { session: sonic, body: { text: 'hey?' } })).status, 403);
assert.equal((await call('/friends/request', { session: sonic, body: { username: 'Tails' } })).status, 403);
assert.equal((await call('/me', { session: tails })).data.blocked[0].username, 'Sonic');
await call('/friends/unblock', { session: tails, body: { username: 'Sonic' } });

// Report goes to the Game Dev list.
await call('/report', { session: tails, body: { username: 'Sonic', reason: 'test' } });
assert.equal((await call('/reports')).status, 403);
const reports = await call('/reports', { headers: { 'X-Dev-Key': 'dev-test-key' } });
assert.equal(reports.data.reports[0].target, 'Sonic');
assert.equal(reports.data.reports[0].snapshot[0].text, 'Race me at Metal City!');

// Own picture: PNG/JPEG/WebP by their first bytes, size cap, public URL, removal by owner and Game Dev.
const png = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 1, 2, 3]).toString('base64');
assert.equal((await call('/picture', { session: sonic, body: { data: Buffer.from('<svg onload=alert(1)>').toString('base64') } })).status, 400);
assert.equal((await call('/picture', { session: sonic, body: { data: Buffer.alloc(70000, 1).toString('base64') } })).status, 400);
view = await call('/picture', { session: sonic, body: { data: 'data:image/png;base64,' + png } });
assert.match(view.data.user.pic, /^\/acct\/pic\/[0-9a-f]{24}\?v=\d+$/);
assert.equal((await call('/me', { session: knux })).data.friends.find(f => f.username === 'Sonic').pic, view.data.user.pic);
const picResponse = await accounts.fetch(new Request('https://api.test' + view.data.user.pic));
assert.equal(picResponse.headers.get('Content-Type'), 'image/png');
assert.equal((await picResponse.arrayBuffer()).byteLength, 11);
assert.equal((await call('/admin/remove-picture', { session: knux, body: { username: 'Sonic' } })).status, 403);
assert.equal((await call('/admin/remove-picture', { body: { username: 'Sonic' }, headers: { 'X-Dev-Key': 'dev-test-key' } })).status, 200);
assert.equal((await call('/me', { session: sonic })).data.user.pic, undefined);
await call('/picture', { session: sonic, body: { data: png } });
assert.equal((await call('/picture', { session: sonic, body: { remove: true } })).data.user.pic, undefined);

// Settings and rename
assert.equal((await call('/settings', { session: sonic, body: { avatar: 'nope' } })).status, 400);
view = await call('/settings', { session: sonic, body: { avatar: '⚡', username: 'SonicTH' } });
assert.equal(view.data.user.username, 'SonicTH');
assert.equal((await call('/settings', { session: sonic, body: { username: 'SonicAgain' } })).status, 429);

// Internal routes used by the Worker
assert.deepEqual((await call('/internal/whoami', { session: knux })).data.username, 'Knuckles');
assert.equal((await call('/internal/taken?name=knuckles')).data.taken, true);

// Sign out and delete
assert.equal((await call('/signout', { session: knux, body: {} })).status, 200);
assert.equal((await call('/me', { session: knux })).status, 401);
assert.equal((await call('/delete', { session: tails, body: { confirm: 'wrong' } })).status, 400);
assert.equal((await call('/delete', { session: tails, body: { confirm: 'tails' } })).status, 200);
assert.equal((await call('/me', { session: sonic })).data.friends.some(f => f.username === 'Tails'), false);
console.log('Accounts: sign-up, email code, friends, DMs, reactions, blocks, reports, settings and deletion passed.');

// Race Room: reactions, account names, stickers
let saved;
let ready;
const context = {
  blockConcurrencyWhile(fn) { ready = fn(); },
  storage: { get: async () => saved, put: async (_, state) => { saved = structuredClone(state); } }
};
const room = new RaceRoom(context, {});
await ready;
const guest = crypto.randomUUID();
const member = crypto.randomUUID();
async function roomCall(path, token, body, account) {
  const headers = { Authorization: 'Bearer ' + token };
  if (account) headers['X-RR-Account'] = account;
  const response = await room.fetch(new Request('http://localhost' + path, { headers, method: body ? 'POST' : 'GET', body: body && JSON.stringify(body) }));
  return { status: response.status, data: await response.json() };
}
const acct = '0123456789abcdef01234567:Shadow';
assert.equal((await roomCall('/chat', member, { text: 'Hello from an account' }, acct)).status, 200);
let state = (await roomCall('/state', guest)).data;
assert.equal(state.messages[0].rider, 'Shadow');
assert.equal(state.messages[0].acct, true);
assert.equal((await roomCall('/state', member, undefined, acct)).data.account, true);
// A forged header that doesn't match the format is ignored.
assert.equal((await roomCall('/state', member, undefined, 'evil')).data.account, false);
const id = state.messages[0].id;
await roomCall('/react', guest, { id, emoji: '👍' });
await roomCall('/react', member, { id, emoji: '👍' }, acct);
state = (await roomCall('/state', guest)).data;
assert.deepEqual(state.messages[0].reactions, [{ e: '👍', n: 2, mine: true }]);
await roomCall('/react', guest, { id, emoji: '👍' });
state = (await roomCall('/state', guest)).data;
assert.deepEqual(state.messages[0].reactions, [{ e: '👍', n: 1, mine: false }]);
assert.equal((await roomCall('/react', guest, { id: 9999, emoji: '👍' })).status, 404);
assert.equal((await roomCall('/react', guest, { id, emoji: 'hi' })).status, 400);
assert.equal((await roomCall('/name', member, { name: 'Other' }, acct)).status, 400);
assert.equal((await roomCall('/chat', guest, { sticker: 'abcdef123' })).status, 503);
console.log('Race Room: reactions, account names and sticker checks passed.');
