// Riders accounts (version 1 of RIDERS-ONLINE-ROADMAP.md, website part): sign-in, usernames, friends,
// direct messages between friends, emoji reactions and stickers. One Durable Object with SQLite storage.
//
// Sign-in, no passwords:
//   - Discord (secrets DISCORD_CLIENT_ID, DISCORD_CLIENT_SECRET)
//   - a 6-digit code by email (secrets RESEND_KEY and MAIL_FROM, e.g. "Riders Rebuilt <login@example.com>")
//   - a test-only sign-in when the variable DEV_LOGIN is "1" (local `wrangler dev` only; never set it live)
// Emails are never stored: only a salted hash, so the same address finds the same account again.
// The website keeps a random session token in localStorage and sends it as X-Session (github.io and
// workers.dev are different sites, so cookies would be blocked).

import { hasLink, cleanText, checkName } from './filter.js';
import { HttpError, fail, MediaPicker, checkEmoji, toggleReaction, reactionView } from './media.js';

const BACK_ORIGINS = [/^https:\/\/teclilla18\.github\.io$/, /^http:\/\/(localhost|127\.0\.0\.1)(:\d+)?$/];
const DAY = 24 * 3600 * 1000;
const SESSION_LIFE = 30 * DAY;        // rolling: every visit extends it
const ONLINE_WINDOW = 2 * 60 * 1000;  // "online" = the website was open in the last two minutes
const MAX_FRIENDS = 200;
const MAX_OUTGOING = 50;
const DM_MAX = 1000;                  // characters
const DM_KEEP = 180 * DAY;
const DM_PAGE = 100;
const PIC_MAX = 64 * 1024;            // bytes; the page sends a 128x128 square
const PIC_TYPES = [                   // checked by the file's first bytes, never by what the browser claims
  { type: 'image/png', test: b => b[0] === 0x89 && b[1] === 0x50 && b[2] === 0x4e && b[3] === 0x47 },
  { type: 'image/jpeg', test: b => b[0] === 0xff && b[1] === 0xd8 && b[2] === 0xff },
  { type: 'image/webp', test: b => b[0] === 0x52 && b[1] === 0x49 && b[2] === 0x46 && b[3] === 0x46 && b[8] === 0x57 && b[9] === 0x45 && b[10] === 0x42 && b[11] === 0x50 }
];
export const AVATARS = ['🦔', '🦊', '🦅', '🐺', '🐱', '🤖', '🐢', '🐰', '🦇', '🐝', '⚡', '🔥', '🌀', '💨', '🏁', '🏆',
  '💍', '⭐', '💎', '🎮', '🚀', '🌪️', '🌊', '🌙'];

function hex(buffer) {
  return Array.from(new Uint8Array(buffer), b => b.toString(16).padStart(2, '0')).join('');
}
async function sha256(text) {
  return hex(await crypto.subtle.digest('SHA-256', new TextEncoder().encode(text)));
}
function randomToken(bytes = 32) {
  const raw = crypto.getRandomValues(new Uint8Array(bytes));
  return btoa(String.fromCharCode(...raw)).replace(/\+/g, '-').replace(/\//g, '_').replace(/=+$/, '');
}
function randomCode() {
  const n = crypto.getRandomValues(new Uint32Array(1))[0] % 1000000;
  return String(n).padStart(6, '0');
}
function sameSecret(a, b) {
  if (!a || !b || a.length !== b.length) return false;
  let diff = 0;
  for (let i = 0; i < a.length; i++) diff |= a.charCodeAt(i) ^ b.charCodeAt(i);
  return diff === 0;
}

// Usernames: 3-16 letters, digits or _, unique ignoring case, never reserved or link-looking.
// The Game Dev (request with the DEV_KEY) may take a reserved name such as GameDev.
export function checkUsername(raw, allowReserved = false) {
  const name = String(raw ?? '').trim();
  if (/\s/.test(name)) return { error: 'Usernames can’t have spaces. Try ' + name.replace(/\s+/g, '_').slice(0, 16) + '.' };
  if (!/^[A-Za-z0-9_]{3,16}$/.test(name)) return { error: 'Usernames are 3 to 16 letters, numbers or _.' };
  const checked = checkName(name);
  if (checked.error && !(allowReserved && /reserved/.test(checked.error))) return { error: checked.error };
  return { name, key: name.toLowerCase() };
}

// Date of birth -> age band. Only the band and the day it changes are kept, never the date itself.
export function ageBand(birth, now = new Date()) {
  const m = String(birth ?? '').match(/^(\d{4})-(\d{2})-(\d{2})$/);
  if (!m) return { error: 'Enter your date of birth.' };
  const [y, mo, d] = [Number(m[1]), Number(m[2]), Number(m[3])];
  const born = new Date(Date.UTC(y, mo - 1, d));
  if (born.getUTCMonth() !== mo - 1 || born > now || y < 1900) return { error: 'Enter your date of birth.' };
  const birthday = years => Date.UTC(y + years, mo - 1, d);
  const age = [...Array(130).keys()].findLast(n => birthday(n) <= now.getTime()) ?? 0;
  if (age < 13) return { error: 'You need to be 13 or older for a Riders account. You can still chat as a guest and play online without one.' };
  if (age < 16) return { band: '13-15', until: birthday(16) };
  if (age < 18) return { band: '16-17', until: birthday(18) };
  return { band: '18+', until: 0 };
}

export class Accounts {
  constructor(ctx, env) {
    this.ctx = ctx;
    this.env = env;
    this.sql = ctx.storage.sql;
    this.hits = new Map();
    this.media = new MediaPicker(env);
    this.lastTidy = 0;
    this.sql.exec(`
      CREATE TABLE IF NOT EXISTS users (id TEXT PRIMARY KEY, username TEXT NOT NULL, ukey TEXT NOT NULL UNIQUE,
        avatar TEXT NOT NULL, band TEXT NOT NULL, band_until INTEGER NOT NULL, created INTEGER NOT NULL,
        seen INTEGER NOT NULL, renamed INTEGER NOT NULL DEFAULT 0, show_online INTEGER NOT NULL DEFAULT 1);
      CREATE TABLE IF NOT EXISTS identities (provider TEXT NOT NULL, subject TEXT NOT NULL, user_id TEXT NOT NULL,
        created INTEGER NOT NULL, PRIMARY KEY (provider, subject));
      CREATE TABLE IF NOT EXISTS sessions (hash TEXT PRIMARY KEY, user_id TEXT NOT NULL, created INTEGER NOT NULL,
        seen INTEGER NOT NULL);
      CREATE TABLE IF NOT EXISTS tickets (hash TEXT PRIMARY KEY, kind TEXT NOT NULL, provider TEXT, subject TEXT,
        extra TEXT, expires INTEGER NOT NULL, tries INTEGER NOT NULL DEFAULT 0);
      CREATE TABLE IF NOT EXISTS friends (a TEXT NOT NULL, b TEXT NOT NULL, since INTEGER NOT NULL, PRIMARY KEY (a, b));
      CREATE TABLE IF NOT EXISTS requests (from_id TEXT NOT NULL, to_id TEXT NOT NULL, created INTEGER NOT NULL,
        PRIMARY KEY (from_id, to_id));
      CREATE TABLE IF NOT EXISTS blocks (blocker TEXT NOT NULL, blocked TEXT NOT NULL, created INTEGER NOT NULL,
        PRIMARY KEY (blocker, blocked));
      CREATE TABLE IF NOT EXISTS dms (id INTEGER PRIMARY KEY AUTOINCREMENT, pair TEXT NOT NULL, from_id TEXT NOT NULL,
        body TEXT NOT NULL, re TEXT, t INTEGER NOT NULL);
      CREATE INDEX IF NOT EXISTS dms_pair ON dms (pair, id);
      CREATE TABLE IF NOT EXISTS dm_read (user_id TEXT NOT NULL, peer_id TEXT NOT NULL, last_id INTEGER NOT NULL,
        PRIMARY KEY (user_id, peer_id));
      CREATE TABLE IF NOT EXISTS reports (id INTEGER PRIMARY KEY AUTOINCREMENT, reporter TEXT NOT NULL,
        target TEXT NOT NULL, reason TEXT, snapshot TEXT NOT NULL, t INTEGER NOT NULL);
    `);
    this.migrate();
  }

  migrate() {
    this.sql.exec('CREATE TABLE IF NOT EXISTS pics (user_id TEXT PRIMARY KEY, data BLOB NOT NULL, type TEXT NOT NULL, t INTEGER NOT NULL)');
    try { this.sql.exec('ALTER TABLE users ADD COLUMN pic INTEGER NOT NULL DEFAULT 0'); } catch { /* already there */ }
    // Time-trial leaderboards: both opt-ins start off (show me on the boards; post my personal bests in Discord).
    try { this.sql.exec('ALTER TABLE users ADD COLUMN lb_public INTEGER NOT NULL DEFAULT 0'); } catch { /* already there */ }
    try { this.sql.exec('ALTER TABLE users ADD COLUMN lb_discord INTEGER NOT NULL DEFAULT 0'); } catch { /* already there */ }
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
      return Response.json({ error: status === 500 ? 'Accounts had a problem. Try again.' : error.message }, { status });
    }
  }

  async route(request) {
    const url = new URL(request.url);
    const path = url.pathname.replace(/\/+$/, '').replace(/^\/acct/, '') || '/';
    const get = request.method === 'GET';
    const ip = (await sha256('ip:' + (request.headers.get('CF-Connecting-IP') || '?'))).slice(0, 24);
    this.tidy();

    if (path === '/internal/whoami') {
      const user = await this.sessionUser(request);
      return Response.json(user ? this.riderView(user) : {});
    }
    let pm;
    if (request.method === 'GET' && (pm = path.match(/^\/pic\/([0-9a-f]{24})$/))) return this.servePicture(pm[1]);
    if (path === '/internal/taken') {
      const name = url.searchParams.get('name') || '';
      return Response.json({ taken: Boolean(this.one('SELECT 1 AS x FROM users WHERE ukey = ?', name.toLowerCase())) });
    }

    // Sign-in
    if (get && path === '/config') return Response.json(this.config());
    if (get && path === '/discord/start') return this.discordStart(url, ip);
    if (get && path === '/discord/callback') return this.discordCallback(url);

    let body = {};
    if (!get) {
      if (request.method !== 'POST') fail(405, 'Bad request.');
      this.limit('post:' + ip, 60, 60 * 1000, 'Slow down a little.');
      try { body = await request.json(); } catch { fail(400, 'Bad request.'); }
      if (!body || typeof body !== 'object') fail(400, 'Bad request.');
    }
    if (!get && path === '/email/start') return Response.json(await this.emailStart(body, ip));
    if (!get && path === '/email/verify') return Response.json(await this.emailVerify(body, ip));
    if (!get && path === '/dev-login') return Response.json(await this.devLogin(body));
    if (!get && path === '/exchange') return Response.json(await this.exchange(body, ip));
    const dev = sameSecret(request.headers.get('X-Dev-Key') || '', this.env.DEV_KEY || '');
    if (!get && path === '/signup') return Response.json(await this.signup(body, ip, dev));
    if (get && path === '/reports') return Response.json(this.reportList(request));
    if (!get && path === '/admin/remove-picture') {
      if (!dev) fail(403, 'Only the Game Dev can do that.');
      const user = this.userByName(body.username);
      this.removePicture(user.id);
      return Response.json({ ok: true });
    }

    // Everything below needs a signed-in rider.
    const me = await this.sessionUser(request, true);
    if (!me) fail(401, 'Sign in again.');
    if (!get) this.limit('user:' + me.id, 40, 60 * 1000, 'Slow down a little.');
    let m;
    if (get && path === '/me') return Response.json(this.meView(me));
    if (!get && path === '/signout') {
      this.sql.exec('DELETE FROM sessions WHERE hash = ?', await sha256(request.headers.get('X-Session') || ''));
      return Response.json({ ok: true });
    }
    if (!get && path === '/signout-everywhere') {
      this.sql.exec('DELETE FROM sessions WHERE user_id = ?', me.id);
      return Response.json({ ok: true });
    }
    if (!get && path === '/settings') return Response.json(await this.tellBoards(me.id, this.settings(me, body, dev)));
    if (!get && path === '/delete') {
      const done = this.deleteAccount(me, body);
      await this.boards('/lb/internal/forget', { id: me.id });
      return Response.json(done);
    }
    if (!get && path === '/picture') return Response.json(await this.tellBoards(me.id, this.setPicture(me, body)));
    if (!get && (m = path.match(/^\/friends\/(request|accept|decline|cancel|remove|block|unblock)$/))) {
      this.friendAction(me, m[1], body.username);
      return Response.json(this.meView(me));
    }
    if (!get && path === '/report') return Response.json(this.report(me, body));
    if ((m = path.match(/^\/dm\/([A-Za-z0-9_]{3,16})$/))) {
      const peer = this.userByName(m[1]);
      if (get) return Response.json(this.dmView(me, peer));
      return Response.json(await this.dmPost(me, peer, body));
    }
    if (!get && path === '/dm-react') return Response.json(this.dmReact(me, body));
    if (get && path === '/media') {
      this.limit('media:' + me.id, 30, 60 * 1000, 'Too many searches. Wait a minute.');
      return Response.json({ items: await this.media.search(url.searchParams.get('kind'), url.searchParams.get('q') || '') });
    }
    if (!get && path === '/dm-delete') return Response.json(this.dmDelete(me, body));
    fail(404, 'Unknown accounts request.');
  }

  config() {
    const e = this.env;
    return {
      discord: Boolean(e.DISCORD_CLIENT_ID && e.DISCORD_CLIENT_SECRET),
      email: Boolean(e.RESEND_KEY && e.MAIL_FROM) || e.DEV_LOGIN === '1',
      test: e.DEV_LOGIN === '1',
      gifs: Boolean(e.GIPHY_KEY),
      avatars: AVATARS
    };
  }

  tidy() {
    const now = Date.now();
    if (now - this.lastTidy < 3600 * 1000) return;
    this.lastTidy = now;
    this.sql.exec('DELETE FROM tickets WHERE expires < ?', now);
    this.sql.exec('DELETE FROM sessions WHERE seen < ?', now - SESSION_LIFE);
    this.sql.exec('DELETE FROM dms WHERE t < ?', now - DM_KEEP);
    this.sql.exec('DELETE FROM reports WHERE t < ?', now - 365 * DAY);
    // Age bands move up on their own (13-15 -> 16-17 -> 18+).
    for (const u of this.rows('SELECT id, band_until FROM users WHERE band_until > 0 AND band_until <= ?', now)) {
      const band = this.one('SELECT band FROM users WHERE id = ?', u.id).band;
      if (band === '13-15') this.sql.exec('UPDATE users SET band = ?, band_until = ? WHERE id = ?', '16-17', u.band_until + 2 * 365.25 * DAY, u.id);
      else this.sql.exec("UPDATE users SET band = '18+', band_until = 0 WHERE id = ?", u.id);
    }
  }

  // ---- sessions ----

  async sessionUser(request, touch = false) {
    const token = request.headers.get('X-Session') || '';
    if (!/^[A-Za-z0-9_-]{20,80}$/.test(token)) return null;
    const hash = await sha256(token);
    const now = Date.now();
    const row = this.one('SELECT s.seen AS sseen, u.* FROM sessions s JOIN users u ON u.id = s.user_id WHERE s.hash = ?', hash);
    if (!row || now - row.sseen > SESSION_LIFE) return null;
    if (touch && now - row.sseen > 30 * 1000) {
      this.sql.exec('UPDATE sessions SET seen = ? WHERE hash = ?', now, hash);
      this.sql.exec('UPDATE users SET seen = ? WHERE id = ?', now, row.id);
    }
    return row;
  }

  async newSession(userId) {
    const token = randomToken();
    const now = Date.now();
    this.sql.exec('INSERT INTO sessions (hash, user_id, created, seen) VALUES (?, ?, ?, ?)', await sha256(token), userId, now, now);
    this.sql.exec('UPDATE users SET seen = ? WHERE id = ?', now, userId);
    // Keep at most 20 signed-in browsers per account.
    this.sql.exec('DELETE FROM sessions WHERE user_id = ? AND hash NOT IN (SELECT hash FROM sessions WHERE user_id = ? ORDER BY seen DESC LIMIT 20)', userId, userId);
    return token;
  }

  // A proven identity (Discord id, hashed email, test name) either signs in or starts a sign-up.
  async finishIdentity(provider, subject, suggested) {
    const known = this.one('SELECT user_id FROM identities WHERE provider = ? AND subject = ?', provider, subject);
    if (known && this.one('SELECT 1 AS x FROM users WHERE id = ?', known.user_id)) {
      return { session: await this.newSession(known.user_id) };
    }
    const ticket = randomToken();
    this.sql.exec('INSERT INTO tickets (hash, kind, provider, subject, extra, expires) VALUES (?, ?, ?, ?, ?, ?)',
      await sha256(ticket), 'signup', provider, subject, '', Date.now() + 30 * 60 * 1000);
    let name = String(suggested || '').replace(/[^A-Za-z0-9_]/g, '').slice(0, 16);
    if (name.length < 3 || checkUsername(name).error || this.userByName(name, false)) name = '';
    return { signup: ticket, suggested: name };
  }

  async takeTicket(raw, kind) {
    if (typeof raw !== 'string' || !/^[A-Za-z0-9_-]{20,80}$/.test(raw)) return null;
    const hash = await sha256(raw);
    const row = this.one('SELECT * FROM tickets WHERE hash = ? AND kind = ?', hash, kind);
    if (!row || row.expires < Date.now()) return null;
    return row;
  }

  // ---- Discord ----

  async discordStart(url, ip) {
    if (!this.config().discord) fail(503, 'Discord sign-in is not set up yet.');
    this.limit('discord:' + ip, 20, 10 * 60 * 1000, 'Too many sign-in attempts. Wait a few minutes.');
    const back = url.searchParams.get('back') || '';
    let origin = '';
    try { origin = new URL(back).origin; } catch {}
    if (!BACK_ORIGINS.some(p => p.test(origin))) fail(400, 'Bad sign-in link.');
    const state = randomToken(24);
    this.sql.exec('INSERT INTO tickets (hash, kind, extra, expires) VALUES (?, ?, ?, ?)',
      await sha256(state), 'oauth', back, Date.now() + 10 * 60 * 1000);
    const go = new URL('https://discord.com/oauth2/authorize');
    go.searchParams.set('client_id', this.env.DISCORD_CLIENT_ID);
    go.searchParams.set('response_type', 'code');
    go.searchParams.set('redirect_uri', url.origin + '/acct/discord/callback');
    go.searchParams.set('scope', 'identify');
    go.searchParams.set('state', state);
    go.searchParams.set('prompt', 'none');
    return Response.redirect(go.toString(), 302);
  }

  async discordCallback(url) {
    const state = await this.takeTicket(url.searchParams.get('state'), 'oauth');
    if (!state) fail(400, 'This sign-in link expired. Go back to the website and try again.');
    this.sql.exec('DELETE FROM tickets WHERE hash = ?', state.hash);
    const back = new URL(state.extra);
    const code = url.searchParams.get('code');
    if (!code) {
      back.hash = 'rr-login-error=cancelled';
      return Response.redirect(back.toString(), 302);
    }
    const tokenResponse = await fetch('https://discord.com/api/oauth2/token', {
      method: 'POST',
      headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
      body: new URLSearchParams({
        client_id: this.env.DISCORD_CLIENT_ID, client_secret: this.env.DISCORD_CLIENT_SECRET,
        grant_type: 'authorization_code', code, redirect_uri: url.origin + '/acct/discord/callback'
      })
    });
    const token = await tokenResponse.json().catch(() => ({}));
    if (!tokenResponse.ok || !token.access_token) fail(502, 'Discord did not confirm the sign-in. Try again.');
    const userResponse = await fetch('https://discord.com/api/users/@me', { headers: { Authorization: 'Bearer ' + token.access_token } });
    const user = await userResponse.json().catch(() => ({}));
    if (!userResponse.ok || !/^\d{5,25}$/.test(user.id || '')) fail(502, 'Discord did not confirm the sign-in. Try again.');
    const result = await this.finishIdentity('discord', user.id, user.username);
    // Hand the result to the page through a one-time code in the address fragment (never sent to a server).
    const once = randomToken(24);
    this.sql.exec('INSERT INTO tickets (hash, kind, extra, expires) VALUES (?, ?, ?, ?)',
      await sha256(once), 'login', JSON.stringify(result), Date.now() + 2 * 60 * 1000);
    back.hash = 'rr-login=' + once;
    return Response.redirect(back.toString(), 302);
  }

  async exchange(body, ip) {
    this.limit('exchange:' + ip, 20, 10 * 60 * 1000, 'Too many sign-in attempts. Wait a few minutes.');
    const row = await this.takeTicket(body.code, 'login');
    if (!row) fail(400, 'This sign-in expired. Try again.');
    this.sql.exec('DELETE FROM tickets WHERE hash = ?', row.hash);
    return JSON.parse(row.extra);
  }

  // ---- email code ----

  async emailHash(raw) {
    const email = String(raw ?? '').trim().toLowerCase();
    if (email.length > 254 || !/^[^\s@]+@[^\s@]+\.[^\s@]{2,}$/.test(email)) fail(400, 'Enter your email address.');
    return { email, hash: await sha256('email:' + (this.env.EMAIL_SALT || 'riders-rebuilt') + ':' + email) };
  }

  async emailStart(body, ip) {
    if (!this.config().email) fail(503, 'Email sign-in is not set up yet.');
    const { email, hash } = await this.emailHash(body.email);
    this.limit('emailip:' + ip, 10, 3600 * 1000, 'Too many codes asked from your connection. Try later.');
    this.limit('email:' + hash, 3, 10 * 60 * 1000, 'We already sent codes to this address. Check your inbox (and spam), or wait 10 minutes.');
    const code = randomCode();
    const key = await sha256('code-for:' + hash);
    this.sql.exec('DELETE FROM tickets WHERE hash = ?', key);
    this.sql.exec('INSERT INTO tickets (hash, kind, subject, extra, expires) VALUES (?, ?, ?, ?, ?)',
      key, 'email', hash, await sha256(hash + ':' + code), Date.now() + 10 * 60 * 1000);
    if (this.env.RESEND_KEY && this.env.MAIL_FROM) {
      const response = await fetch('https://api.resend.com/emails', {
        method: 'POST',
        headers: { Authorization: 'Bearer ' + this.env.RESEND_KEY, 'Content-Type': 'application/json' },
        body: JSON.stringify({
          from: this.env.MAIL_FROM, to: [email], subject: 'Your Riders Rebuilt code: ' + code,
          text: 'Your Riders Rebuilt sign-in code is ' + code + '\n\nIt works for 10 minutes. If you did not ask for it, ignore this email.'
        })
      });
      if (!response.ok) fail(502, 'The email could not be sent. Try again in a minute.');
      return { sent: true };
    }
    return { sent: true, testCode: code }; // test sign-in only (DEV_LOGIN=1, no email service)
  }

  async emailVerify(body, ip) {
    const { hash } = await this.emailHash(body.email);
    this.limit('verifyip:' + ip, 30, 10 * 60 * 1000, 'Too many tries. Wait a few minutes.');
    const key = await sha256('code-for:' + hash);
    const row = this.one("SELECT * FROM tickets WHERE hash = ? AND kind = 'email'", key);
    if (!row || row.expires < Date.now()) fail(400, 'That code expired. Ask for a new one.');
    if (row.tries >= 5) {
      this.sql.exec('DELETE FROM tickets WHERE hash = ?', key);
      fail(400, 'Too many wrong codes. Ask for a new one.');
    }
    const code = String(body.code ?? '').replace(/\D/g, '');
    if (!sameSecret(await sha256(hash + ':' + code), row.extra)) {
      this.sql.exec('UPDATE tickets SET tries = tries + 1 WHERE hash = ?', key);
      fail(400, 'That code is not right. Check the email and try again.');
    }
    this.sql.exec('DELETE FROM tickets WHERE hash = ?', key);
    return this.finishIdentity('email', hash, '');
  }

  async devLogin(body) {
    if (this.env.DEV_LOGIN !== '1') fail(404, 'Unknown accounts request.');
    const name = String(body.name ?? '').trim().slice(0, 40);
    if (!name) fail(400, 'Type any test name.');
    return this.finishIdentity('test', name.toLowerCase(), name);
  }

  async signup(body, ip, dev = false) {
    const ticket = await this.takeTicket(body.ticket, 'signup');
    if (!ticket) fail(400, 'This sign-up expired. Sign in again.');
    this.limit('signup:' + ip, 10, 3600 * 1000, 'Too many new accounts from your connection. Try later.');
    const age = ageBand(body.birth);
    if (age.error) {
      if (age.band === undefined && /13 or older/.test(age.error)) this.sql.exec('DELETE FROM tickets WHERE hash = ?', ticket.hash);
      fail(400, age.error);
    }
    const name = checkUsername(body.username, dev);
    if (name.error) fail(400, name.error);
    if (this.userByName(name.name, false)) fail(409, 'That username is taken. Try another one.');
    if (this.one('SELECT 1 AS x FROM identities WHERE provider = ? AND subject = ?', ticket.provider, ticket.subject)) {
      fail(409, 'This sign-in already has an account. Sign in again.');
    }
    const avatar = AVATARS.includes(body.avatar) ? body.avatar : AVATARS[0];
    const id = (await sha256('user:' + randomToken())).slice(0, 24);
    const now = Date.now();
    this.sql.exec('INSERT INTO users (id, username, ukey, avatar, band, band_until, created, seen) VALUES (?, ?, ?, ?, ?, ?, ?, ?)',
      id, name.name, name.key, avatar, age.band, age.until, now, now);
    this.sql.exec('INSERT INTO identities (provider, subject, user_id, created) VALUES (?, ?, ?, ?)', ticket.provider, ticket.subject, id, now);
    this.sql.exec('DELETE FROM tickets WHERE hash = ?', ticket.hash);
    return { session: await this.newSession(id) };
  }

  // ---- profile ----

  userByName(name, required = true) {
    const user = this.one('SELECT * FROM users WHERE ukey = ?', String(name ?? '').toLowerCase());
    if (!user && required) fail(404, 'No rider with that username.');
    return user;
  }

  isOnline(user) {
    return Boolean(user.show_online) && Date.now() - user.seen < ONLINE_WINDOW;
  }

  card(user) {
    const out = { username: user.username, avatar: user.avatar };
    if (user.pic) out.pic = '/acct/pic/' + user.id + '?v=' + user.pic;
    return out;
  }

  // ---- own profile pictures ----

  setPicture(me, body) {
    if (body.remove) {
      this.removePicture(me.id);
      return this.meView(this.one('SELECT * FROM users WHERE id = ?', me.id));
    }
    this.limit('pic:' + me.id, 6, 3600 * 1000, 'You changed your picture a lot. Try again later.');
    const b64 = typeof body.data === 'string' ? body.data.replace(/^data:[^,]*,/, '') : '';
    if (!b64 || b64.length > PIC_MAX * 1.4 || !/^[A-Za-z0-9+/]+=*$/.test(b64)) fail(400, 'That picture is too big. Try another one.');
    let bytes;
    try { bytes = Uint8Array.from(atob(b64), c => c.charCodeAt(0)); } catch { fail(400, 'That picture could not be read.'); }
    if (bytes.length > PIC_MAX) fail(400, 'That picture is too big. Try another one.');
    const kind = PIC_TYPES.find(k => k.test(bytes));
    if (!kind) fail(400, 'Use a PNG, JPEG or WebP picture.');
    const now = Date.now();
    this.sql.exec('INSERT OR REPLACE INTO pics (user_id, data, type, t) VALUES (?, ?, ?, ?)', me.id, bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength), kind.type, now);
    this.sql.exec('UPDATE users SET pic = ? WHERE id = ?', now, me.id);
    return this.meView(this.one('SELECT * FROM users WHERE id = ?', me.id));
  }

  removePicture(userId) {
    this.sql.exec('DELETE FROM pics WHERE user_id = ?', userId);
    this.sql.exec('UPDATE users SET pic = 0 WHERE id = ?', userId);
  }

  servePicture(userId) {
    const row = this.one('SELECT data, type FROM pics WHERE user_id = ?', userId);
    if (!row) return new Response('Not found', { status: 404, headers: { 'Cache-Control': 'no-store' } });
    return new Response(new Uint8Array(row.data), {
      headers: {
        'Content-Type': row.type, 'Cache-Control': 'public, max-age=86400', 'X-Content-Type-Options': 'nosniff',
        'Content-Security-Policy': "default-src 'none'", 'Cross-Origin-Resource-Policy': 'cross-origin'
      }
    });
  }

  // What the leaderboards keep about a rider: the name and picture to show, and the two opt-ins.
  riderView(user) {
    return { id: user.id, username: user.username, avatar: user.avatar, pic: user.pic || 0,
      lbPublic: Boolean(user.lb_public), lbDiscord: Boolean(user.lb_public && user.lb_discord) };
  }

  // Calls the Boards object (leaderboards). A failure there never breaks the account action.
  async boards(path, body) {
    if (!this.env.BOARDS) return;
    try {
      const stub = this.env.BOARDS.get(this.env.BOARDS.idFromName('main'));
      await stub.fetch(new Request('https://boards' + path, { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) }));
    } catch (error) { console.error(error); }
  }
  async tellBoards(userId, result) {
    const user = this.one('SELECT * FROM users WHERE id = ?', userId);
    if (user) await this.boards('/lb/internal/rider', this.riderView(user));
    return result;
  }

  meView(me) {
    const friendRows = this.rows(`SELECT u.* FROM friends f JOIN users u ON u.id = (CASE WHEN f.a = ? THEN f.b ELSE f.a END)
      WHERE f.a = ? OR f.b = ?`, me.id, me.id, me.id);
    const friends = friendRows.map(u => {
      const pair = [me.id, u.id].sort().join(':');
      const read = this.one('SELECT last_id FROM dm_read WHERE user_id = ? AND peer_id = ?', me.id, u.id)?.last_id || 0;
      const unread = this.one('SELECT COUNT(*) AS n FROM dms WHERE pair = ? AND from_id = ? AND id > ?', pair, u.id, read).n;
      const last = this.one('SELECT MAX(t) AS t FROM dms WHERE pair = ?', pair).t || 0;
      return { ...this.card(u), online: this.isOnline(u), unread, last };
    }).sort((a, b) => b.last - a.last || Number(b.online) - Number(a.online) || a.username.localeCompare(b.username));
    const names = q => this.rows(q, me.id).map(u => this.card(u));
    return {
      user: { ...this.card(me), created: me.created, showOnline: Boolean(me.show_online),
        lbPublic: Boolean(me.lb_public), lbDiscord: Boolean(me.lb_public && me.lb_discord),
        canRename: Date.now() - me.renamed > 30 * DAY, teen: me.band !== '18+' },
      friends,
      incoming: names('SELECT u.* FROM requests r JOIN users u ON u.id = r.from_id WHERE r.to_id = ? ORDER BY r.created DESC'),
      outgoing: names('SELECT u.* FROM requests r JOIN users u ON u.id = r.to_id WHERE r.from_id = ? ORDER BY r.created DESC'),
      blocked: names('SELECT u.* FROM blocks b JOIN users u ON u.id = b.blocked WHERE b.blocker = ? ORDER BY b.created DESC')
    };
  }

  settings(me, body, dev = false) {
    if (body.avatar !== undefined) {
      if (!AVATARS.includes(body.avatar)) fail(400, 'Pick one of the pictures.');
      this.sql.exec('UPDATE users SET avatar = ? WHERE id = ?', body.avatar, me.id);
    }
    if (body.showOnline !== undefined) this.sql.exec('UPDATE users SET show_online = ? WHERE id = ?', body.showOnline ? 1 : 0, me.id);
    if (body.lbPublic !== undefined) this.sql.exec('UPDATE users SET lb_public = ? WHERE id = ?', body.lbPublic ? 1 : 0, me.id);
    if (body.lbDiscord !== undefined) this.sql.exec('UPDATE users SET lb_discord = ? WHERE id = ?', body.lbDiscord ? 1 : 0, me.id);
    if (body.username !== undefined && body.username !== me.username) {
      const name = checkUsername(body.username, dev);
      if (name.error) fail(400, name.error);
      const other = this.userByName(name.name, false);
      if (other && other.id !== me.id) fail(409, 'That username is taken. Try another one.');
      if (Date.now() - me.renamed < 30 * DAY && name.key !== me.ukey) fail(429, 'You can change your username once every 30 days.');
      this.sql.exec('UPDATE users SET username = ?, ukey = ?, renamed = ? WHERE id = ?', name.name, name.key,
        name.key === me.ukey ? me.renamed : Date.now(), me.id);
    }
    return this.meView(this.one('SELECT * FROM users WHERE id = ?', me.id));
  }

  deleteAccount(me, body) {
    if (String(body.confirm ?? '').toLowerCase() !== me.ukey) fail(400, 'Type your username to confirm.');
    for (const q of ['DELETE FROM sessions WHERE user_id = ?', 'DELETE FROM identities WHERE user_id = ?',
      'DELETE FROM friends WHERE a = ?1 OR b = ?1', 'DELETE FROM requests WHERE from_id = ?1 OR to_id = ?1',
      'DELETE FROM blocks WHERE blocker = ?1 OR blocked = ?1', 'DELETE FROM dm_read WHERE user_id = ?1 OR peer_id = ?1',
      "DELETE FROM dms WHERE pair LIKE '%' || ?1 || '%'", 'DELETE FROM pics WHERE user_id = ?', 'DELETE FROM users WHERE id = ?']) {
      this.sql.exec(q, me.id);
    }
    return { ok: true };
  }

  // ---- friends ----

  blockedEitherWay(a, b) {
    return Boolean(this.one('SELECT 1 AS x FROM blocks WHERE (blocker = ? AND blocked = ?) OR (blocker = ? AND blocked = ?)', a, b, b, a));
  }

  areFriends(a, b) {
    const [x, y] = [a, b].sort();
    return Boolean(this.one('SELECT 1 AS x FROM friends WHERE a = ? AND b = ?', x, y));
  }

  makeFriends(a, b) {
    const [x, y] = [a, b].sort();
    this.sql.exec('INSERT OR IGNORE INTO friends (a, b, since) VALUES (?, ?, ?)', x, y, Date.now());
    this.sql.exec('DELETE FROM requests WHERE (from_id = ? AND to_id = ?) OR (from_id = ? AND to_id = ?)', a, b, b, a);
  }

  friendCount(id) {
    return this.one('SELECT COUNT(*) AS n FROM friends WHERE a = ? OR b = ?', id, id).n;
  }

  friendAction(me, action, username) {
    const other = this.userByName(username);
    if (other.id === me.id) fail(400, 'That’s you!');
    const now = Date.now();
    const [x, y] = [me.id, other.id].sort();
    if (action === 'request') {
      this.limit('friendreq:' + me.id, 20, 3600 * 1000, 'That’s a lot of friend requests. Try again later.');
      if (this.blockedEitherWay(me.id, other.id)) fail(403, 'You can’t add this rider.');
      if (this.areFriends(me.id, other.id)) fail(409, 'You are already friends.');
      if (this.one('SELECT 1 AS x FROM requests WHERE from_id = ? AND to_id = ?', other.id, me.id)) {
        if (this.friendCount(me.id) >= MAX_FRIENDS || this.friendCount(other.id) >= MAX_FRIENDS) fail(400, 'The friends list is full (200).');
        this.makeFriends(me.id, other.id);
        return;
      }
      if (this.friendCount(me.id) >= MAX_FRIENDS) fail(400, 'Your friends list is full (200).');
      if (this.one('SELECT COUNT(*) AS n FROM requests WHERE from_id = ?', me.id).n >= MAX_OUTGOING) {
        fail(400, 'You have a lot of requests waiting. Cancel some first.');
      }
      this.sql.exec('INSERT OR IGNORE INTO requests (from_id, to_id, created) VALUES (?, ?, ?)', me.id, other.id, now);
    } else if (action === 'accept') {
      if (!this.one('SELECT 1 AS x FROM requests WHERE from_id = ? AND to_id = ?', other.id, me.id)) fail(404, 'That request is gone.');
      if (this.friendCount(me.id) >= MAX_FRIENDS || this.friendCount(other.id) >= MAX_FRIENDS) fail(400, 'The friends list is full (200).');
      this.makeFriends(me.id, other.id);
    } else if (action === 'decline') {
      this.sql.exec('DELETE FROM requests WHERE from_id = ? AND to_id = ?', other.id, me.id);
    } else if (action === 'cancel') {
      this.sql.exec('DELETE FROM requests WHERE from_id = ? AND to_id = ?', me.id, other.id);
    } else if (action === 'remove') {
      this.sql.exec('DELETE FROM friends WHERE a = ? AND b = ?', x, y);
    } else if (action === 'block') {
      this.sql.exec('DELETE FROM friends WHERE a = ? AND b = ?', x, y);
      this.sql.exec('DELETE FROM requests WHERE (from_id = ? AND to_id = ?) OR (from_id = ? AND to_id = ?)', me.id, other.id, other.id, me.id);
      this.sql.exec('INSERT OR IGNORE INTO blocks (blocker, blocked, created) VALUES (?, ?, ?)', me.id, other.id, now);
    } else if (action === 'unblock') {
      this.sql.exec('DELETE FROM blocks WHERE blocker = ? AND blocked = ?', me.id, other.id);
    }
  }

  // ---- direct messages (friends only) ----

  dmMessage(row, me) {
    const body = JSON.parse(row.body);
    const out = { id: row.id, mine: row.from_id === me.id, t: row.t, ...body };
    const re = row.re ? JSON.parse(row.re) : null;
    if (re && Object.keys(re).length) out.reactions = reactionView(re, me.id);
    return out;
  }

  dmView(me, peer) {
    if (!this.areFriends(me.id, peer.id)) fail(403, 'You can only message friends.');
    const pair = [me.id, peer.id].sort().join(':');
    const rows = this.rows('SELECT * FROM (SELECT * FROM dms WHERE pair = ? ORDER BY id DESC LIMIT ?) ORDER BY id', pair, DM_PAGE);
    const lastId = rows.length ? rows[rows.length - 1].id : 0;
    if (lastId) {
      this.sql.exec(`INSERT INTO dm_read (user_id, peer_id, last_id) VALUES (?, ?, ?)
        ON CONFLICT (user_id, peer_id) DO UPDATE SET last_id = MAX(last_id, excluded.last_id)`, me.id, peer.id, lastId);
    }
    return {
      friend: { ...this.card(peer), online: this.isOnline(peer) },
      blocked: this.blockedEitherWay(me.id, peer.id),
      messages: rows.map(r => this.dmMessage(r, me))
    };
  }

  async dmPost(me, peer, body) {
    if (!this.areFriends(me.id, peer.id) || this.blockedEitherWay(me.id, peer.id)) fail(403, 'You can only message friends.');
    const text = cleanText(body.text);
    const gifId = typeof body.gif === 'string' ? body.gif : '';
    const stickerId = gifId ? '' : typeof body.sticker === 'string' ? body.sticker : '';
    if (!text && !gifId && !stickerId) fail(400, 'Type a message first.');
    if ([...text].length > DM_MAX) fail(400, 'Messages can be up to ' + DM_MAX + ' characters.');
    // Links only from adults whose account is at least a week old (and never to a teen).
    const peerTeen = peer.band !== '18+';
    if (text && hasLink(text) && (me.band !== '18+' || peerTeen || Date.now() - me.created < 7 * DAY)) {
      fail(400, 'Links can’t be sent in this chat.');
    }
    this.limit('dm:' + me.id, 20, 60 * 1000, 'Slow down a little.');
    const today = this.one('SELECT COUNT(*) AS n FROM dms WHERE from_id = ? AND t > ?', me.id, Date.now() - DAY).n;
    if (today >= 300) fail(429, 'That’s the most messages for today. Try again tomorrow.');
    const message = {};
    if (text) message.text = text;
    if (gifId) message.gif = await this.media.check('gif', gifId);
    if (stickerId) message.sticker = await this.media.check('sticker', stickerId);
    const pair = [me.id, peer.id].sort().join(':');
    this.sql.exec('INSERT INTO dms (pair, from_id, body, t) VALUES (?, ?, ?, ?)', pair, me.id, JSON.stringify(message), Date.now());
    return this.dmView(me, peer);
  }

  dmRow(me, id) {
    const row = this.one('SELECT * FROM dms WHERE id = ?', Number(id) || 0);
    if (!row || !row.pair.split(':').includes(me.id)) fail(404, 'That message is gone.');
    return row;
  }

  dmReact(me, body) {
    const emoji = checkEmoji(body.emoji);
    if (!emoji) fail(400, 'Pick one emoji to react with.');
    const row = this.dmRow(me, body.id);
    const peerId = row.pair.split(':').find(id => id !== me.id) || me.id;
    if (!this.areFriends(me.id, peerId) || this.blockedEitherWay(me.id, peerId)) fail(403, 'You can only react in chats with friends.');
    this.limit('dmreact:' + me.id, 30, 60 * 1000, 'That’s a lot of reactions. Wait a minute.');
    const re = toggleReaction(row.re ? JSON.parse(row.re) : {}, emoji, me.id);
    this.sql.exec('UPDATE dms SET re = ? WHERE id = ?', Object.keys(re).length ? JSON.stringify(re) : null, row.id);
    return { ok: true, reactions: reactionView(re, me.id) };
  }

  dmDelete(me, body) {
    const row = this.dmRow(me, body.id);
    if (row.from_id !== me.id) fail(403, 'You can only delete your own messages.');
    this.sql.exec('DELETE FROM dms WHERE id = ?', row.id);
    return { ok: true };
  }

  // ---- reports (read by the Game Dev with the DEV_KEY) ----

  report(me, body) {
    const other = this.userByName(body.username);
    this.limit('report:' + me.id, 10, 3600 * 1000, 'You sent a lot of reports. Try again later.');
    const pair = [me.id, other.id].sort().join(':');
    const recent = this.rows('SELECT from_id, body, t FROM dms WHERE pair = ? ORDER BY id DESC LIMIT 30', pair)
      .map(r => ({ from: r.from_id === me.id ? me.username : other.username, ...JSON.parse(r.body), t: r.t })).reverse();
    const reason = cleanText(body.reason).slice(0, 300);
    this.sql.exec('INSERT INTO reports (reporter, target, reason, snapshot, t) VALUES (?, ?, ?, ?, ?)',
      me.username, other.username, reason, JSON.stringify(recent), Date.now());
    if (body.block) this.friendAction(me, 'block', other.username);
    return { ok: true };
  }

  reportList(request) {
    if (!sameSecret(request.headers.get('X-Dev-Key') || '', this.env.DEV_KEY || '')) fail(403, 'Only the Game Dev can do that.');
    return { reports: this.rows('SELECT * FROM reports ORDER BY id DESC LIMIT 100').map(r => ({ ...r, snapshot: JSON.parse(r.snapshot) })) };
  }
}
