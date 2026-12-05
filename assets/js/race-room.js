(() => {
  'use strict';
  const byId = id => document.getElementById(id);
  const app = byId('race-room');
  const board = byId('race-board');
  const lobby = byId('race-lobby');
  const status = byId('race-status');
  const create = byId('race-create');
  const codeForm = byId('race-code-form');
  const resume = byId('race-resume');
  const tokenKey = 'riders-plus-race-identity';
  const devKeyName = 'riders-race-dev-key';
  const lobbyPattern = /^#[0-9a-f-]{36}$/;
  const MAX_TEXT = 240;
  const EMOJI = ['😀', '😂', '🤣', '😅', '😎', '🤩', '🥳', '😮', '😢', '😡', '🤔', '🙏', '👍', '👎', '👏', '🙌', '💪', '🤝',
    '👋', '✌️', '🔥', '⚡', '💨', '🏁', '🏆', '🥇', '🥈', '🥉', '🎮', '🕹️', '💍', '⭐', '🌀', '💙', '💛', '❤️', '💯', '✅',
    '❌', '⏱️', '🚀', '🌪️', '🦔', '🦅', '🐺', '🐱', '🤖', '👀', 'GG'];
  let api_base = app.dataset.api;
  try {
    const override = new URLSearchParams(location.search).get('api');
    if (override && /^(localhost|127\.0\.0\.1)$/.test(location.hostname)) api_base = override;
  } catch {}

  let identity;
  let devKey = '';
  try {
    identity = localStorage.getItem(tokenKey);
    if (!identity) {
      identity = crypto.randomUUID();
      localStorage.setItem(tokenKey, identity);
    }
    devKey = localStorage.getItem(devKeyName) || '';
  } catch {
    identity ||= crypto.randomUUID();
  }

  let timer;
  let refreshing = false;
  let refreshAgain = false;
  let pending = false;
  let connectionFailed = false;
  let rider = '';
  let isDev = false;
  let gifsReady = false;
  let currentLobby = null;
  let activeRoom = null;
  let lastActivity = Date.now();
  const logKeys = new WeakMap();
  const messageTime = new Intl.DateTimeFormat(undefined, { month: 'short', day: 'numeric', hour: 'numeric', minute: '2-digit' });
  const fullMessageTime = new Intl.DateTimeFormat(undefined, { dateStyle: 'full', timeStyle: 'long' });

  // Same idea as the server's filter (server/race-room/filter.js); here only to grey out Send early.
  function hasLink(text) {
    const view = String(text).normalize('NFKC').toLowerCase()
      .replace(/[。｡․‧·∙⋅・]/g, '.')
      .replace(/\p{Cf}/gu, '')
      .replace(/\s*(?:\[\s*\.\s*\]|\(\s*\.\s*\)|\{\s*\.\s*\}|\[\s*dot\s*\]|\(\s*dot\s*\)|\{\s*dot\s*\}|<\s*dot\s*>)\s*/g, '.')
      .replace(/(\S)\s+dot\s+(?=\S)/g, '$1.');
    return /[a-z][a-z0-9+.-]{1,15}:\/\/|(?:^|[^a-z0-9])www\d?\.|\b\d{1,3}(?:\.\d{1,3}){3}\b|\b(?:discord(?:app)?|dsc)\s*\.?\s*gg\b/.test(view) ||
      /(?:^|[^\p{L}\p{N}_-])[\p{L}\p{N}-]{1,63}(?:\.[\p{L}\p{N}-]{1,63})*\.(?:com|net|org|gg|io|ly|me|co|xyz|tv|app|dev|info|biz|us|uk|ru|de|fr|br|link|site|online|store|shop|live|fun|club|top|click|to|be|sh|ai|cc|ws|tk|gl|lol|page|pro|win|vip|games|chat|news|blog|email|zip|mov|art|fm|im|tw|su|tech|space|website|cloud|stream)(?![\p{L}\p{N}])/u.test(view);
  }

  function showStatus(text, error = false) {
    if (status.textContent !== text) status.textContent = text;
    status.toggleAttribute('data-error', error);
  }

  async function api(path, data) {
    const options = {
      headers: { Authorization: 'Bearer ' + identity },
      credentials: 'omit',
      referrerPolicy: 'no-referrer',
      signal: AbortSignal.timeout(9000)
    };
    if (devKey) options.headers['X-Dev-Key'] = devKey;
    const session = window.RRAccount?.token();
    if (session) options.headers['X-Session'] = session;
    if (data !== undefined) {
      options.method = 'POST';
      options.headers['Content-Type'] = 'application/json';
      options.body = JSON.stringify(data);
    }
    const response = await fetch(api_base + path, options);
    const result = await response.json();
    if (!response.ok) throw Object.assign(new Error(result.error), { status: response.status });
    return result;
  }

  function roomId() {
    return lobbyPattern.test(location.hash) ? location.hash.slice(1) : '';
  }

  function openRoom(id) {
    if (id) history.pushState(null, '', '#' + id);
    else history.pushState(null, '', location.pathname + location.search);
    resetRoom();
    refresh();
  }

  function resetRoom() {
    activeRoom = null;
    byId('race-join').hidden = true;
    byId('race-members').hidden = true;
    byId('race-invite-link').hidden = true;
    byId('race-code-value').textContent = '';
    const log = byId('race-lobby-log');
    logKeys.delete(log);
    log.replaceChildren();
    codeForm.reset();
    byId('race-lobby-meta').textContent = '';
  }

  // The 200 px animation as WebP: the same picture as 200.gif at about 40% of the bytes.
  function gifUrl(id) {
    return /^[A-Za-z0-9]{5,40}$/.test(id) ? 'https://media.giphy.com/media/' + id + '/200.webp' : '';
  }

  // Only Game Dev messages can hold links, pictures and videos (the server refuses links from everyone else).
  // A link to a picture or video file shows the picture or a player under the text.
  function addLinks(target, text, row) {
    const pattern = /\bhttps?:\/\/[^\s<>"]+|\b(?:[a-z0-9-]+\.)+[a-z]{2,}(?:\/[^\s<>"]*)?/gi;
    let last = 0;
    const media = [];
    for (const match of text.matchAll(pattern)) {
      const url = match[0].replace(/[.,!?;:)\]]+$/, '');
      if (!hasLink(url)) continue;
      const href = /^https?:\/\//i.test(url) ? url : 'https://' + url;
      target.append(text.slice(last, match.index));
      const link = document.createElement('a');
      link.href = href;
      link.textContent = url;
      link.target = '_blank';
      link.rel = 'noopener noreferrer nofollow';
      target.append(link);
      last = match.index + url.length;
      const path = href.split(/[?#]/)[0].toLowerCase();
      if (/\.(png|jpe?g|gif|webp|avif)$/.test(path)) {
        const image = document.createElement('img');
        image.className = 'race-media';
        image.src = href;
        image.alt = 'Picture from the Game Dev';
        image.loading = 'lazy';
        image.referrerPolicy = 'no-referrer';
        media.push(image);
      } else if (/\.(mp4|webm|mov)$/.test(path)) {
        const video = document.createElement('video');
        video.className = 'race-media';
        video.src = href;
        video.controls = true;
        video.preload = 'metadata';
        video.playsInline = true;
        media.push(video);
      }
    }
    target.append(text.slice(last));
    row.append(...media);
  }

  function modButton(label, path, id) {
    const button = document.createElement('button');
    button.type = 'button';
    button.className = 'race-mod';
    button.textContent = label;
    button.addEventListener('click', () => {
      if (path === '/admin/delete' && !window.confirm('Delete this message?')) return;
      action(button, () => api(path, { id }));
    });
    return button;
  }

  function editButton(message) {
    const button = document.createElement('button');
    button.type = 'button';
    button.className = 'race-mod';
    button.textContent = 'Edit';
    button.addEventListener('click', () => {
      const text = window.prompt('Edit your message', message.text || '');
      if (text === null || text === (message.text || '')) return;
      action(button, () => api('/admin/edit', { id: message.id, text }));
    });
    return button;
  }

  function drawMessages(list, messages) {
    const version = message => String(message.edited || '') + '|' + JSON.stringify(message.reactions || []);
    const key = (isDev ? 'dev|' : '') + messages.map(message => message.id + ':' + version(message)).join('|');
    if (logKeys.get(list) === key) return;
    logKeys.set(list, key);
    const nearEnd = list.scrollHeight - list.clientHeight - list.scrollTop < 80;
    // Signing in or out as the Game Dev adds or removes the Delete / Mute buttons: draw every row again.
    const mode = (isDev ? 'dev' : 'rider') + (muted ? '-muted' : '');
    if (list.dataset.mode !== mode) {
      list.dataset.mode = mode;
      list.replaceChildren();
    }
    const previous = new Map(Array.from(list.children).map(item => [item.dataset.key, item]));
    const keep = new Set();
    for (const message of messages) {
      const id = String(message.id);
      keep.add(id);
      const current = previous.get(id);
      if (current?.dataset.version === version(message)) continue;
      const row = document.createElement('li');
      row.dataset.key = id;
      row.dataset.version = version(message);
      if (message.dev) row.classList.add('is-dev');
      const author = document.createElement('strong');
      author.className = 'race-author';
      author.textContent = message.rider;
      row.append(author);
      if (message.acct) {
        const badge = document.createElement('span');
        badge.className = 'rr-verified';
        badge.title = 'Riders account';
        badge.setAttribute('aria-label', 'Riders account');
        badge.textContent = '✓';
        row.append(badge);
      }
      const sent = new Date(message.t);
      if (Number.isFinite(sent.getTime())) {
        const time = document.createElement('time');
        time.className = 'race-message-time';
        time.dateTime = sent.toISOString();
        time.title = fullMessageTime.format(sent);
        time.textContent = messageTime.format(sent);
        row.append(time);
      }
      if (message.looking) {
        const badge = document.createElement('span');
        badge.className = 'race-lfr-badge';
        badge.textContent = '🏁 Looking for a race';
        row.append(badge);
      }
      if (message.text) {
        const text = document.createElement('span');
        text.className = 'race-text';
        row.append(text);
        if (message.dev) addLinks(text, message.text, row);
        else text.textContent = message.text;
      }
      if (message.gif && gifUrl(message.gif.id)) {
        const image = document.createElement('img');
        image.className = 'race-gif';
        image.src = gifUrl(message.gif.id);
        image.alt = 'GIF';
        image.loading = 'lazy';
        image.referrerPolicy = 'no-referrer';
        image.width = Math.round(message.gif.w * (120 / message.gif.h)) || 160;
        image.height = 120;
        image.addEventListener('load', () => { if (nearEnd) list.scrollTop = list.scrollHeight; }, { once: true });
        row.append(image);
      }
      const sticker = message.sticker && window.RRChat.mediaImage(message.sticker, 'sticker', () => { if (nearEnd) list.scrollTop = list.scrollHeight; });
      if (sticker) row.append(sticker);
      if (message.edited) {
        const edited = document.createElement('span');
        edited.className = 'race-message-time';
        edited.textContent = 'Edited';
        row.append(edited);
      }
      row.append(window.RRChat.reactionBar(message.reactions, async emoji => {
        const result = await api('/react', { id: message.id, emoji });
        lastActivity = Date.now();
        return result;
      }, !muted));
      if (isDev && (!message.dev || message.mine)) {
        const tools = document.createElement('span');
        tools.className = 'race-mod-tools';
        if (message.dev) tools.append(editButton(message));
        tools.append(modButton('Delete', '/admin/delete', message.id));
        if (!message.dev) tools.append(modButton('Mute', '/admin/mute', message.id));
        row.append(tools);
      }
      if (current) current.replaceWith(row);
      else list.append(row);
    }
    for (const [id, row] of previous) {
      if (!keep.has(id)) row.remove();
    }
    if (!messages.length) {
      const row = document.createElement('li');
      row.dataset.key = 'empty';
      row.className = 'race-empty';
      row.textContent = 'Quiet in here. Say hi!';
      list.append(row);
    } else {
      list.querySelector('.race-empty')?.remove();
    }
    if (messages.length && messages[messages.length - 1].t > Date.now() - 120000) lastActivity = Date.now();
    if (nearEnd) list.scrollTop = list.scrollHeight;
  }

  function drawLobbies(lobbies) {
    const list = byId('race-lobbies');
    const found = new Map(Array.from(list.children).map(item => [item.dataset.lobbyId, item]));
    for (const { id, host, platform } of lobbies) {
      if (found.delete(id)) continue;
      const row = document.createElement('li');
      row.dataset.lobbyId = id;
      const label = document.createElement('span');
      label.textContent = host + ' · ' + platform;
      const link = document.createElement('a');
      link.href = '#' + id;
      link.textContent = 'View lobby';
      link.addEventListener('click', event => {
        if (event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return;
        event.preventDefault();
        openRoom(id);
      });
      row.append(label, link);
      list.append(row);
    }
    for (const row of found.values()) row.remove();
    if (!lobbies.length) {
      const row = document.createElement('li');
      row.textContent = 'No open public lobbies. Create one to find a partner.';
      list.append(row);
    }
  }

  function drawRoom(id, info) {
    const changed = activeRoom?.id !== id;
    activeRoom = { id, ...info };
    byId('race-lobby-meta').textContent = info.participant
      ? [info.platform, info.listed ? 'Public listing' : 'Invite only', info.guest ? info.host + ' and ' + info.guest : 'Waiting for a race partner'].join(' · ')
      : info.platform + (info.full ? ' · This lobby is full' : ' · One spot open');
    byId('race-join').hidden = info.participant || info.full;
    byId('race-members').hidden = !info.participant;
    board.hidden = true;
    lobby.hidden = false;
    if (changed) byId('race-lobby-title').focus();
    if (!info.participant) return;
    byId('race-leave').querySelector('.btn-in').textContent = info.isHost ? 'Close lobby' : 'Leave lobby';
    codeForm.hidden = !info.isHost || !info.guest;
    byId('race-code-clear').hidden = !info.isHost || !info.gameCode;
    byId('race-code-value').textContent = info.gameCode ? 'Game code: ' + info.gameCode : 'No game invite shared yet.';
    drawMessages(byId('race-lobby-log'), info.messages);
  }

  let muted = false;
  function drawMe(data) {
    rider = data.rider;
    isDev = Boolean(data.dev);
    gifsReady = Boolean(data.gifs);
    muted = Boolean(data.muted);
    const account = Boolean(data.account);
    const note = byId('race-account-note');
    if (note) {
      note.querySelector('.race-account-in').hidden = !account;
      note.querySelector('.race-account-out').hidden = account;
    }
    const name = byId('race-my-name');
    name.textContent = rider;
    name.classList.toggle('is-dev', isDev);
    byId('race-name-edit').hidden = isDev || account;
    for (const button of document.querySelectorAll('.race-gif-toggle, .race-sticker-toggle')) button.hidden = !gifsReady;
    byId('race-muted').hidden = !data.muted;
    byId('race-dev-tools').hidden = !isDev;
    for (const input of document.querySelectorAll('.race-input')) input.dispatchEvent(new Event('input'));
  }

  function schedule() {
    clearTimeout(timer);
    // Every 4 s while people are chatting, every 8 s when the room is quiet (keeps the free server plan happy).
    const delay = Date.now() - lastActivity < 3 * 60 * 1000 ? 4000 : 8000;
    if (!document.hidden) timer = setTimeout(refresh, delay);
  }

  /* Browsing now, Looking for a race (30 minutes, shown as a badge on your messages) */
  let lookingMine = false;
  function drawPresence(data) {
    if (typeof data.browsing === 'number') {
      byId('race-browsing').textContent = '👀 ' + data.browsing + (data.browsing === 1 ? ' rider here now' : ' riders here now');
    }
    lookingMine = Boolean(data.lookingMine);
    const button = byId('race-looking');
    button.setAttribute('aria-pressed', String(lookingMine));
    button.classList.toggle('is-on', lookingMine);
    button.querySelector('.btn-in').textContent = lookingMine ? '🏁 Looking for a race (tap to stop)' : '🏁 Looking for a race';
    const list = data.looking || [];
    byId('race-looking-list').textContent = list.length ? 'Looking now: ' + list.join(', ') : '';
  }
  byId('race-looking').addEventListener('click', async () => {
    try {
      drawPresence(await api('/looking', { on: !lookingMine }));
      refresh();
    } catch (error) {
      showStatus(error.message || 'Could not change that. Try again.', true);
    }
  });

  /* Online now: counts from the relay server, through the Race Room server's /online (cached 15 s) */
  async function drawOnline() {
    try {
      const r = await fetch(api_base + '/online', { credentials: 'omit', signal: AbortSignal.timeout(8000) });
      const s = await r.json();
      const set = (id, v) => { byId(id).textContent = s.up ? String(v ?? 0) : '–'; };
      set('rs-online', s.players_online); set('rs-racing', s.players_racing);
      set('rs-rooms', s.public_rooms); set('rs-today', s.races_today);
      byId('rs-note').textContent = s.up ? 'Live from the Riders Rebuilt online server.' : 'The online server is not answering right now. Home network rooms still work.';
    } catch {
      byId('rs-note').textContent = 'Could not load the online numbers. Try again in a minute.';
    }
  }
  if (byId('race-stats')) { drawOnline(); setInterval(() => { if (!document.hidden) drawOnline(); }, 20000); }

  async function refresh() {
    if (refreshing) {
      refreshAgain = true;
      return;
    }
    refreshing = true;
    const id = roomId();
    try {
      if (!rider || !id) {
        const data = await api('/state');
        if (roomId() !== id) return;
        drawMe(data);
        drawPresence(data);
        currentLobby = data.currentLobby;
        drawMessages(byId('race-public-log'), data.messages);
        drawLobbies(data.lobbies);
        resume.hidden = !currentLobby;
        create.hidden = Boolean(currentLobby);
      }
      if (id) {
        const info = await api('/rooms/' + id);
        if (roomId() !== id) return;
        drawRoom(id, info);
      } else {
        lobby.hidden = true;
        const openingChat = board.hidden && location.hash === '#race-public-title';
        board.hidden = false;
        if (openingChat) byId('race-public-title').scrollIntoView({ behavior: 'instant' });
      }
      if (connectionFailed || !status.hasAttribute('data-error')) showStatus('Connected as ' + rider);
      connectionFailed = false;
    } catch (error) {
      if (roomId() !== id) return;
      if (error.status === 403 && devKey && /Game Dev key/.test(error.message)) {
        setDevKey('');
        showStatus(error.message, true);
        refreshAgain = true;
      } else if (id && error.status === 404) {
        history.replaceState(null, '', location.pathname + location.search);
        resetRoom();
        showStatus(error.message, true);
        refreshAgain = true;
      } else {
        connectionFailed = true;
        showStatus(error.status ? error.message : 'Connection interrupted. Reconnecting…', true);
      }
    } finally {
      refreshing = false;
      if (refreshAgain) {
        refreshAgain = false;
        refresh();
      } else schedule();
    }
  }

  async function action(button, task) {
    if (pending) return false;
    pending = true;
    if (button) button.disabled = true;
    let ok = false;
    try {
      await task();
      ok = true;
      lastActivity = Date.now();
      showStatus('Connected as ' + rider);
      await refresh();
    } catch (error) {
      showStatus(error.status ? error.message : 'Could not reach the Race Room. Try again.', true);
    } finally {
      if (button) button.disabled = false;
      pending = false;
    }
    return ok;
  }

  // One chat box (public or lobby): text, emoji, GIFs. `path` gives the server path for sending.
  function setupComposer(form, path) {
    const input = form.querySelector('.race-input');
    const send = form.querySelector('.race-send');
    const warn = form.querySelector('.race-link-warn');
    const count = form.querySelector('.race-count');
    const emojiBox = form.querySelector('.race-emoji');
    const gifBox = form.querySelector('.race-gifs');
    const stickerBox = form.querySelector('.race-stickers');
    input.maxLength = MAX_TEXT * 2;

    function update() {
      const length = [...input.value].length;
      const link = !isDev && hasLink(input.value);
      warn.hidden = !link;
      count.textContent = length > MAX_TEXT - 40 ? length + ' / ' + MAX_TEXT : '';
      count.toggleAttribute('data-over', length > MAX_TEXT);
      send.disabled = link || !input.value.trim() || length > MAX_TEXT;
    }
    input.addEventListener('input', update);
    update();

    form.addEventListener('submit', async event => {
      event.preventDefault();
      if (send.disabled) return;
      const text = input.value;
      if (await action(send, () => api(path(), { text }))) {
        input.value = '';
        closePickers();
        update();
        input.focus();
      } else update();
    });

    function closePickers(except) {
      if (except !== emojiBox) emojiBox.hidden = true;
      if (except !== gifBox) gifBox.hidden = true;
      if (except !== stickerBox) stickerBox.hidden = true;
    }

    for (const emoji of EMOJI) {
      const button = document.createElement('button');
      button.type = 'button';
      button.textContent = emoji;
      button.setAttribute('aria-label', 'Add ' + emoji);
      button.addEventListener('click', () => {
        const start = input.selectionStart ?? input.value.length;
        const end = input.selectionEnd ?? input.value.length;
        const insert = emoji === 'GG' ? 'GG ' : emoji;
        input.setRangeText(insert, start, end, 'end');
        update();
        input.focus();
      });
      emojiBox.querySelector('.race-emoji-grid').append(button);
    }
    form.querySelector('.race-emoji-toggle').addEventListener('click', () => {
      closePickers(emojiBox);
      emojiBox.hidden = !emojiBox.hidden;
    });

    // GIFs and stickers (both from GIPHY): one picker each, shared with direct messages (chat-kit.js).
    const searchMedia = async (kind, q) => {
      const result = await api('/gifs?kind=' + kind + '&q=' + encodeURIComponent(q));
      return (kind === 'sticker' ? result.stickers : result.gifs) || [];
    };
    const sendMedia = (kind, id) => action(null, () => api(path(), { [kind]: id }));
    const gifPicker = window.RRChat.mediaPicker(gifBox, 'gif', searchMedia, sendMedia);
    const stickerPicker = window.RRChat.mediaPicker(stickerBox, 'sticker', searchMedia, sendMedia);
    form.querySelector('.race-gif-toggle').addEventListener('click', () => {
      const show = gifBox.hidden;
      closePickers();
      if (show) gifPicker.open();
    });
    form.querySelector('.race-sticker-toggle').addEventListener('click', () => {
      const show = stickerBox.hidden;
      closePickers();
      if (show) stickerPicker.open();
    });
    form.addEventListener('keydown', event => {
      if (event.key === 'Escape') closePickers();
    });
  }

  // Name
  const nameForm = byId('race-name-form');
  byId('race-name-edit').addEventListener('click', () => {
    nameForm.hidden = !nameForm.hidden;
    if (!nameForm.hidden) {
      nameForm.elements.name.value = rider.startsWith('Rider ') ? '' : rider;
      nameForm.elements.name.focus();
    }
  });
  nameForm.addEventListener('submit', event => {
    event.preventDefault();
    const name = nameForm.elements.name.value;
    action(event.submitter, async () => {
      const result = await api('/name', { name });
      rider = result.rider;
      byId('race-my-name').textContent = rider;
      nameForm.hidden = true;
    });
  });
  byId('race-name-cancel').addEventListener('click', () => { nameForm.hidden = true; });

  // Tabs: Race Room / Rules
  const tabs = Array.from(document.querySelectorAll('.race-tabs [role="tab"]'));
  function showTab(tab) {
    for (const other of tabs) {
      const selected = other === tab;
      other.setAttribute('aria-selected', String(selected));
      other.tabIndex = selected ? 0 : -1;
      byId(other.getAttribute('aria-controls')).hidden = !selected;
    }
  }
  for (const link of document.querySelectorAll('a[href$="#race-public-title"]')) {
    link.addEventListener('click', () => showTab(byId('race-tab-room')));
  }
  for (const tab of tabs) {
    tab.addEventListener('click', () => showTab(tab));
    tab.addEventListener('keydown', event => {
      const step = event.key === 'ArrowRight' ? 1 : event.key === 'ArrowLeft' ? -1 : 0;
      if (!step) return;
      const next = tabs[(tabs.indexOf(tab) + step + tabs.length) % tabs.length];
      next.focus();
      showTab(next);
    });
  }
  for (const link of document.querySelectorAll('[data-open-rules]')) {
    link.addEventListener('click', event => {
      event.preventDefault();
      showTab(byId('race-tab-rules'));
      byId('race-tab-rules').focus();
    });
  }

  // Game Dev sign-in: open race-room.html#dev once on your own browser, paste the key.
  function setDevKey(value) {
    devKey = value;
    try {
      if (value) localStorage.setItem(devKeyName, value);
      else localStorage.removeItem(devKeyName);
    } catch {}
    rider = '';
  }
  const devForm = byId('race-dev-form');
  function checkDevHash() {
    if (location.hash === '#dev') {
      devForm.hidden = false;
      history.replaceState(null, '', location.pathname + location.search);
    }
  }
  devForm.addEventListener('submit', event => {
    event.preventDefault();
    setDevKey(devForm.elements.key.value.trim());
    devForm.reset();
    devForm.hidden = true;
    refresh();
  });
  byId('race-dev-signout').addEventListener('click', () => {
    setDevKey('');
    refresh();
  });
  byId('race-dev-unmute').addEventListener('click', event => {
    action(event.currentTarget, () => api('/admin/unmute-all', {}));
  });

  create.addEventListener('submit', event => {
    event.preventDefault();
    const fields = new FormData(create);
    action(event.submitter, async () => {
      const result = await api('/lobbies', { platform: fields.get('platform'), listed: fields.get('visibility') === 'public' });
      openRoom(result.id);
    });
  });
  codeForm.addEventListener('submit', event => {
    event.preventDefault();
    const code = new FormData(codeForm).get('code').trim();
    action(event.submitter, async () => {
      await api('/rooms/' + roomId() + '/code', { code });
      codeForm.reset();
    });
  });
  byId('race-code-clear').addEventListener('click', event => {
    action(event.currentTarget, () => api('/rooms/' + roomId() + '/code', { code: null }));
  });
  byId('race-join').addEventListener('click', event => {
    action(event.currentTarget, () => api('/rooms/' + roomId() + '/join', {}));
  });
  byId('race-leave').addEventListener('click', event => {
    action(event.currentTarget, async () => {
      await api('/rooms/' + roomId() + '/leave', {});
      openRoom(null);
    });
  });
  byId('race-copy').addEventListener('click', async () => {
    const link = new URL(location.pathname + '#' + roomId(), location.origin).href;
    try {
      await navigator.clipboard.writeText(link);
      showStatus('Lobby link copied.');
    } catch {
      const field = byId('race-invite-url');
      field.value = link;
      byId('race-invite-link').hidden = false;
      field.select();
    }
  });
  byId('race-back').addEventListener('click', () => openRoom(null));
  resume.addEventListener('click', () => {
    if (currentLobby) openRoom(currentLobby);
  });
  setupComposer(byId('race-public-form'), () => '/chat');
  setupComposer(byId('race-lobby-form'), () => '/rooms/' + roomId() + '/chat');
  window.addEventListener('popstate', () => {
    checkDevHash();
    resetRoom();
    refresh();
  });
  window.addEventListener('hashchange', checkDevHash);
  document.addEventListener('visibilitychange', () => {
    if (document.hidden) clearTimeout(timer);
    else refresh();
  });
  checkDevHash();
  refresh();
})();
