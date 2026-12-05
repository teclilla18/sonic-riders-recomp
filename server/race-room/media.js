// GIFs, stickers and emoji reactions, shared by the Race Room (worker.js) and Riders accounts (accounts.js).
// GIFs and stickers both come from GIPHY (one GIPHY_KEY): stickers are GIPHY's animated pictures with a
// see-through background, the same kind of stickers most chat apps offer.

import { cleanText } from './filter.js';

export class HttpError extends Error {
  constructor(status, message) {
    super(message);
    this.status = status;
  }
}
export function fail(status, message) {
  throw new HttpError(status, message);
}

const RATING = 'pg';
const KINDS = {
  gif: { path: 'gifs', type: 'gif', word: 'GIF', plural: 'GIFs' },
  sticker: { path: 'stickers', type: 'sticker', word: 'sticker', plural: 'stickers' }
};
const ID = /^[A-Za-z0-9]{5,40}$/;

export function mediaKind(kind) {
  return KINDS[kind] ? kind : 'gif';
}

async function giphy(env, kind, path, params) {
  const key = env.GIPHY_KEY;
  if (!key) fail(503, 'GIFs and stickers are not set up yet.');
  const url = new URL('https://api.giphy.com/v1/' + KINDS[kind].path + path);
  url.searchParams.set('api_key', key);
  for (const [k, v] of Object.entries(params)) url.searchParams.set(k, v);
  const response = await fetch(url, { cf: { cacheTtl: 300 } });
  if (!response.ok) {
    fail(response.status === 404 ? 400 : 502,
      response.status === 404 ? 'That ' + KINDS[kind].word + ' is not available.' : 'GIPHY did not answer. Try again.');
  }
  return response.json();
}

function info(item, kind) {
  const image = item?.images?.fixed_height;
  if (!item || item.type !== KINDS[kind].type || !ID.test(item.id || '') || !image) return null;
  return { id: item.id, w: Number(image.width) || 200, h: Number(image.height) || 200,
    title: String(item.title || KINDS[kind].word).slice(0, 80) };
}

// One cache per server object: what the picker showed can be sent without asking GIPHY again.
export class MediaPicker {
  constructor(env) {
    this.env = env;
    this.seen = new Map(); // kind:id -> info
  }

  async search(kind, query) {
    kind = mediaKind(kind);
    const q = cleanText(query).slice(0, 50);
    const data = q
      ? await giphy(this.env, kind, '/search', { q, limit: '24', rating: RATING, lang: 'en', ...(kind === 'gif' ? { bundle: 'messaging_non_clips' } : {}) })
      : await giphy(this.env, kind, '/trending', { limit: '24', rating: RATING, ...(kind === 'gif' ? { bundle: 'messaging_non_clips' } : {}) });
    const items = (data.data || []).map(item => info(item, kind)).filter(Boolean);
    for (const item of items) this.remember(kind, item);
    return items;
  }

  remember(kind, item) {
    this.seen.set(kind + ':' + item.id, item);
    if (this.seen.size > 3000) this.seen.clear();
  }

  // Only pictures the picker offered (or that GIPHY rates G / PG) can be sent. Returns { id, w, h }.
  async check(kind, id) {
    const k = KINDS[kind];
    if (typeof id !== 'string' || !ID.test(id)) fail(400, 'Only ' + k.plural + ' from the picker can be sent.');
    let item = this.seen.get(kind + ':' + id);
    if (!item) {
      // GIPHY looks up GIFs and stickers by id on the same /gifs/<id> route; `type` says which one it is.
      const data = await giphy(this.env, 'gif', '/' + id, {});
      const found = data.data;
      if (!found || !['g', 'pg'].includes(found.rating)) fail(400, 'That ' + k.word + ' can’t be sent here.');
      item = info(found, kind);
      if (!item) fail(400, 'Only ' + k.plural + ' from the picker can be sent.');
      this.remember(kind, item);
    }
    return { id: item.id, w: item.w, h: item.h };
  }
}

// Reactions: one emoji (any, with skin tones, flags and ZWJ sequences) per tap; a second tap takes it back.
const segmenter = new Intl.Segmenter('en', { granularity: 'grapheme' });
export const MAX_REACTION_KINDS = 12; // different emoji on one message
export const MAX_MY_REACTIONS = 6;    // different emoji one person puts on one message

export function checkEmoji(raw) {
  const emoji = String(raw ?? '').normalize('NFC');
  if (!emoji || emoji.length > 32) return null;
  const parts = [...segmenter.segment(emoji)];
  if (parts.length !== 1) return null;
  if (!/\p{Extended_Pictographic}|\p{Regional_Indicator}|⃣/u.test(emoji)) return null;
  if (/[\p{L}\p{N}]/u.test(emoji.replace(/[#*0-9]️?⃣/u, ''))) return null;
  return emoji;
}

// reactions: { emoji: [who, ...] } (insertion order kept). Returns the updated object.
export function toggleReaction(reactions, emoji, who) {
  const map = reactions && typeof reactions === 'object' ? reactions : {};
  const list = map[emoji] || [];
  const index = list.indexOf(who);
  if (index >= 0) {
    list.splice(index, 1);
    if (list.length) map[emoji] = list;
    else delete map[emoji];
    return map;
  }
  if (!map[emoji] && Object.keys(map).length >= MAX_REACTION_KINDS) fail(400, 'This message has enough different reactions.');
  const mine = Object.values(map).filter(people => people.includes(who)).length;
  if (mine >= MAX_MY_REACTIONS) fail(400, 'You can add up to ' + MAX_MY_REACTIONS + ' reactions to one message.');
  map[emoji] = [...list, who];
  return map;
}

export function reactionView(reactions, who) {
  return Object.entries(reactions || {}).map(([e, people]) => ({ e, n: people.length, mine: people.includes(who) }));
}
