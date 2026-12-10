// Time Attack leaderboards page. Reads the public boards from the Race Room Worker (/lb/*) and, for a signed-in
// rider, links the game, shows their own times and keeps the two privacy switches. Rider names and every other
// piece of server text go in with textContent, never as HTML.
(() => {
  'use strict';
  const A = window.RRAccount;
  const app = document.getElementById('lb-app');
  if (!A || !app) return;
  const byId = id => document.getElementById(id);
  const status = byId('lb-status');
  const GEAR = { board: 'Board', skate: 'Skates', bike: 'Bike' };
  const PLATFORM = { windows: 'Windows', linux: 'Linux', android: 'Android', switch: 'Switch', switch2: 'Switch 2', ios: 'iPhone / iPad', macos: 'Mac' };
  const RESULT = { auto_accepted: 'Counts', verified: 'Checked ✓', pending_review: 'Waiting for a check', rejected: 'Does not count' };
  const RULES = { vanilla: 'Original', rebuilt: 'Rebuilt' };
  const PAGE = 50;
  let meta = null, offset = 0;

  function say(text, bad) {
    status.textContent = text || '';
    status.hidden = !text;
    status.classList.toggle('is-error', Boolean(bad));
  }
  async function lb(path, data) {
    const init = { headers: {}, credentials: 'omit', referrerPolicy: 'no-referrer', signal: AbortSignal.timeout(10000) };
    if (A.token()) init.headers['X-Session'] = A.token();
    if (data !== undefined) {
      init.method = 'POST';
      init.headers['Content-Type'] = 'application/json';
      init.body = JSON.stringify(data);
    }
    let response;
    try { response = await fetch(A.base() + '/lb' + path, init); }
    catch { throw new Error('Could not reach the server. Check your connection and try again.'); }
    const result = await response.json().catch(() => ({}));
    // An old sign-in: forget it quietly; the page then shows the signed-out box.
    if (response.status === 401 && init.headers['X-Session']) A.setSession('');
    if (!response.ok) throw Object.assign(new Error(result.error || 'Something went wrong.'), { status: response.status });
    return result;
  }
  function el(tag, text, cls) {
    const node = document.createElement(tag);
    if (text !== undefined && text !== null) node.textContent = text;
    if (cls) node.className = cls;
    return node;
  }
  function row(cells) {
    const tr = document.createElement('tr');
    for (const cell of cells) {
      const td = document.createElement('td');
      if (cell instanceof Node) td.append(cell); else td.textContent = cell ?? '';
      tr.append(td);
    }
    return tr;
  }
  function riderLink(rider) {
    const a = el('a', null, 'lb-rider');
    a.href = 'leaderboards.html?u=' + encodeURIComponent(rider.username);
    if (rider.pic) {
      const img = new Image(24, 24);
      img.src = A.base() + rider.pic;
      img.alt = '';
      img.loading = 'lazy';
      a.append(img);
    } else {
      a.append(el('span', rider.avatar || '🏁', 'lb-avatar'));
    }
    a.append(el('span', rider.username));
    return a;
  }
  const day = t => new Date(t).toLocaleDateString(undefined, { year: 'numeric', month: 'short', day: 'numeric' });
  const place = rank => rank ? '#' + rank : '';
  const character = id => (meta && meta.characters[id]) || '';
  function boardLink(track, ruleset, text) {
    const a = el('a', text);
    a.href = 'leaderboards.html?track=' + track + (ruleset === 'rebuilt' ? '&ruleset=rebuilt' : '');
    return a;
  }
  function bestRows(body, bests) {
    body.replaceChildren(...bests.map(b => row([boardLink(b.track.id, b.ruleset, b.track.name), RULES[b.ruleset], place(b.rank), el('b', b.time),
      character(b.character), GEAR[b.gear_type], day(b.date)])));
  }

  // ---- public boards ----

  function readUrl() {
    const p = new URLSearchParams(location.search);
    return { track: p.get('track') || '', ruleset: p.get('ruleset') === 'rebuilt' ? 'rebuilt' : 'vanilla',
      character: p.get('character') || '', gear: p.get('gear_type') || '', player: p.get('u') || '' };
  }
  function writeUrl() {
    const p = new URLSearchParams();
    const api = new URLSearchParams(location.search).get('api'); // local testing only (account-core.js)
    if (api) p.set('api', api);
    if (byId('lb-track').value) p.set('track', byId('lb-track').value);
    if (byId('lb-ruleset').value === 'rebuilt') p.set('ruleset', 'rebuilt');
    if (byId('lb-track').value && byId('lb-character').value) p.set('character', byId('lb-character').value);
    if (byId('lb-track').value && byId('lb-gear').value) p.set('gear_type', byId('lb-gear').value);
    const q = p.toString();
    history.replaceState(null, '', location.pathname + (q ? '?' + q : '') + location.hash);
  }

  function drawIndex() {
    const ruleset = byId('lb-ruleset').value;
    byId('lb-index').replaceChildren(...meta.tracks.map(track => {
      const card = el('a', null, 'lb-card');
      card.href = 'leaderboards.html?track=' + track.id + (ruleset === 'rebuilt' ? '&ruleset=rebuilt' : '');
      card.addEventListener('click', event => { event.preventDefault(); byId('lb-track').value = String(track.id); offset = 0; show(); });
      const board = track[ruleset];
      card.append(el('h3', track.name));
      card.append(board.best ? el('p', board.best.time + ' · ' + board.best.rider.username, 'lb-best') : el('p', 'No times yet', 'muted'));
      if (board.riders) card.append(el('p', board.riders === 1 ? '1 rider' : board.riders + ' riders', 'muted'));
      return card;
    }));
  }

  async function drawBoard() {
    const track = byId('lb-track').value, ruleset = byId('lb-ruleset').value;
    const q = new URLSearchParams({ ruleset, limit: String(PAGE), offset: String(offset) });
    if (byId('lb-character').value) q.set('character', byId('lb-character').value);
    if (byId('lb-gear').value) q.set('gear_type', byId('lb-gear').value);
    const data = await lb('/track/' + track + '?' + q);
    byId('lb-board-title').textContent = data.track.name + ' · ' + (ruleset === 'rebuilt' ? 'Riders Rebuilt rules' : 'Original rules');
    byId('lb-rows').replaceChildren(...data.rows.map(r => {
      const tr = row([place(r.rank), riderLink(r.rider), el('b', r.time + (r.verified ? ' ✓' : '')), r.laps.join(' · '), character(r.character),
        GEAR[r.gear_type], PLATFORM[r.platform] || r.platform, day(r.date)]);
      if (r.rank <= 3) tr.className = 'lb-top lb-top' + r.rank;
      return tr;
    }));
    byId('lb-empty').hidden = data.total > 0;
    byId('lb-prev').hidden = offset === 0;
    byId('lb-next').hidden = offset + PAGE >= data.total;
  }

  async function show() {
    const onBoard = Boolean(byId('lb-track').value);
    writeUrl();
    byId('lb-index').hidden = onBoard;
    byId('lb-board').hidden = !onBoard;
    for (const node of document.querySelectorAll('.lb-board-only')) node.hidden = !onBoard;
    try {
      if (onBoard) await drawBoard(); else drawIndex();
      say('');
    } catch (error) { say(error.message, true); }
  }

  async function showPlayer(name) {
    try {
      const data = await lb('/player/' + encodeURIComponent(name));
      byId('lb-player-name').textContent = data.rider.username + ': best times';
      bestRows(byId('lb-player-rows'), data.bests);
      byId('lb-player').hidden = false;
    } catch (error) { say(error.status === 404 ? 'That rider is not on the leaderboards.' : error.message, true); }
  }

  // ---- my times ----

  function drawMine(data) {
    byId('lb-public').checked = data.public;
    byId('lb-discord').checked = data.discord;
    byId('lb-discord').disabled = !data.public;
    bestRows(byId('lb-my-bests'), data.bests);
    byId('lb-my-none').hidden = data.bests.length > 0;
    byId('lb-my-runs').replaceChildren(...data.runs.map(r => row([r.track.name, RULES[r.ruleset], r.time,
      RESULT[r.status] + (r.reason ? ': ' + r.reason : ''), day(r.date)])));
    byId('lb-devices').replaceChildren(...(data.devices.length ? data.devices.map(d => {
      const li = el('li');
      li.append(el('span', d.name + ' (' + (PLATFORM[d.platform] || d.platform) + '), linked ' + day(d.created)));
      const remove = el('button', 'Remove', 'btn-link');
      remove.type = 'button';
      remove.addEventListener('click', () => mine(() => lb('/device/remove', { id: d.id }), 'Removed.'));
      li.append(' ', remove);
      return li;
    }) : [el('li', 'No game is linked yet.', 'muted')]));
  }
  async function mine(action, done) {
    try {
      const data = await action();
      if (data && data.runs) drawMine(data);
      if (done) say(done);
      return data;
    } catch (error) { say(error.status === 401 ? '' : error.message, error.status !== 401); return null; }
  }
  async function loadMine() {
    const signedIn = A.signedIn();
    byId('lb-signedout').hidden = signedIn;
    byId('lb-mine').hidden = !signedIn;
    if (signedIn) await mine(() => lb('/mine'));
  }
  async function saveSwitches() {
    const lbPublic = byId('lb-public').checked;
    try {
      await A.api('/settings', { lbPublic, lbDiscord: lbPublic && byId('lb-discord').checked });
      await mine(() => lb('/mine'), 'Saved.');
      if (meta) { meta = await lb('/tracks'); show(); }
    } catch (error) { say(error.message, true); }
  }

  byId('lb-link-form').addEventListener('submit', async event => {
    event.preventDefault();
    const linked = await mine(() => lb('/link/confirm', { code: event.target.code.value.trim() }));
    if (!linked) return;
    event.target.reset();
    await mine(() => lb('/mine'), 'Linked! The game will say so in a moment.');
  });
  byId('lb-public').addEventListener('change', saveSwitches);
  byId('lb-discord').addEventListener('change', saveSwitches);
  byId('lb-forget').addEventListener('click', async () => {
    const name = prompt('This deletes all your times, input logs and linked games. It cannot be undone.\nType your username to confirm:');
    if (name) await mine(() => lb('/forget-me', { confirm: name.trim() }), 'Your leaderboard data is deleted.');
  });
  for (const id of ['lb-track', 'lb-ruleset', 'lb-character', 'lb-gear']) byId(id).addEventListener('change', () => { offset = 0; show(); });
  byId('lb-prev').addEventListener('click', () => { offset = Math.max(0, offset - PAGE); show(); });
  byId('lb-next').addEventListener('click', () => { offset += PAGE; show(); });
  A.onChange(loadMine);

  (async () => {
    await A.ready;
    const want = readUrl();
    try {
      meta = await lb('/tracks');
      for (const track of meta.tracks) byId('lb-track').append(new Option(track.name, String(track.id)));
      meta.characters.forEach((name, id) => byId('lb-character').append(new Option(name, String(id))));
      byId('lb-track').value = meta.tracks.some(t => String(t.id) === want.track) ? want.track : '';
      byId('lb-ruleset').value = want.ruleset;
      byId('lb-character').value = want.character;
      byId('lb-gear').value = want.gear;
      if (want.player) await showPlayer(want.player);
      else { byId('lb-boards').hidden = false; await show(); }
    } catch (error) { say(error.message, true); }
    await loadMine();
  })();
})();
