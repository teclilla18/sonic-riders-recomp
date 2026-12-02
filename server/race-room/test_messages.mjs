import assert from 'node:assert/strict';
import { RaceRoom } from './worker.js';

let saved;
let ready;
const context = {
  blockConcurrencyWhile(fn) { ready = fn(); },
  storage: {
    get: async () => saved,
    put: async (_, state) => { saved = structuredClone(state); }
  }
};
const devKey = 'local-test-key';
let room = new RaceRoom(context, { DEV_KEY: devKey });
await ready;

const owner = crypto.randomUUID();
const other = crypto.randomUUID();
async function request(path, token, dev, body) {
  const headers = { Authorization: 'Bearer ' + token };
  if (dev) headers['X-Dev-Key'] = devKey;
  return room.fetch(new Request('http://localhost' + path, {
    headers, method: body ? 'POST' : 'GET', body: body && JSON.stringify(body)
  }));
}

assert.equal((await request('/chat', owner, true, { text: 'Original' })).status, 200);
const [original] = (await (await request('/state', owner, true)).json()).messages;
assert.equal(original.mine, true);
assert.equal(original.dev, true);

const edit = { id: original.id, text: 'Updated https://example.com' };
assert.equal((await request('/admin/edit', owner, false, edit)).status, 403);
assert.equal((await request('/admin/edit', other, true, edit)).status, 403);
assert.equal((await request('/admin/edit', owner, true, { ...edit, text: ' ' })).status, 400);
assert.equal((await request('/admin/edit', owner, true, { ...edit, text: 'a'.repeat(241) })).status, 400);
assert.equal((await request('/admin/delete', other, true, edit)).status, 403);
assert.equal((await request('/admin/delete', owner, false, edit)).status, 403);
assert.equal((await request('/admin/edit', owner, true, edit)).status, 200);

room = new RaceRoom(context, { DEV_KEY: devKey });
await ready;
const [edited] = (await (await request('/state', other, false)).json()).messages;
assert.equal(edited.id, original.id);
assert.equal(edited.t, original.t);
assert.equal(edited.text, edit.text);
assert.ok(edited.edited > original.t);
assert.equal(edited.mine, undefined);

assert.equal((await request('/admin/delete', owner, true, { id: original.id })).status, 200);
assert.deepEqual((await (await request('/state', other, false)).json()).messages, []);
assert.equal((await request('/admin/edit', owner, true, edit)).status, 404);
console.log('Race Room message ownership, editing, timestamps and deletion passed.');
