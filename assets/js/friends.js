// Friends and messages page: sign-in, username, friends, requests, private chats with reactions, GIFs and stickers.
(() => {
  'use strict';
  const byId = id => document.getElementById(id);
  const A = window.RRAccount;
  const K = window.RRChat;
  const status = byId('rr-status');
  const views = { signin: byId('rr-signin'), signup: byId('rr-signup'), home: byId('rr-home'), settings: byId('rr-settings') };
  const timeFormat = new Intl.DateTimeFormat(undefined, { month: 'short', day: 'numeric', hour: 'numeric', minute: '2-digit' });
  const EMOJI = ['😀', '😂', '🤣', '😅', '😎', '🤩', '🥳', '😮', '😢', '😡', '🤔', '🙏', '👍', '👎', '👏', '🙌', '💪', '🤝',
    '👋', '✌️', '🔥', '⚡', '💨', '🏁', '🏆', '🥇', '🥈', '🥉', '🎮', '🕹️', '💍', '⭐', '🌀', '💙', '💛', '❤️', '💯', '✅',
    '❌', '⏱️', '🚀', '🌪️', '🦔', '🦅', '🐺', '🐱', '🤖', '👀'];

  let config = { avatars: [] };
  let me = null;
  let peer = '';          // username of the open chat
  let meTimer, chatTimer;
  let lastDmKey = '';

  function say(text, error = false) {
    status.textContent = text;
    status.toggleAttribute('data-error', error);
    status.hidden = !text;
  }
  function show(name) {
    for (const [key, el] of Object.entries(views)) el.hidden = key !== name;
  }
  function el(tag, cls, text) {
    const node = document.createElement(tag);
    if (cls) node.className = cls;
    if (text !== undefined) node.textContent = text;
    return node;
  }
  function button(label, onClick, cls = 'btn btn-ghost btn-sm') {
    const b = el('button', cls);
    b.type = 'button';
    const inner = el('span', 'btn-in', label);
    b.append(inner);
    b.addEventListener('click', onClick);
    return b;
  }
  async function act(task, okText) {
    try {
      const result = await task();
      if (okText) say(okText);
      return result ?? true;
    } catch (error) {
      say(error.message, true);
      if (error.status === 401) start();
      return null;
    }
  }

  // A rider's picture: their uploaded picture if they have one, otherwise their emoji.
  function setAvatar(node, card) {
    node.replaceChildren();
    if (card.pic) {
      const image = document.createElement('img');
      image.src = A.base() + card.pic;
      image.alt = '';
      image.loading = 'lazy';
      image.referrerPolicy = 'no-referrer';
      image.addEventListener('error', () => { node.replaceChildren(); node.textContent = card.avatar; }, { once: true });
      node.append(image);
    } else node.textContent = card.avatar;
    return node;
  }
  const avatarEl = card => setAvatar(el('span', 'rr-avatar'), card);

  function avatarGrid(box, current, pick) {
    box.replaceChildren();
    for (const a of config.avatars) {
      const b = el('button', 'rr-avatar-pick' + (a === current ? ' is-on' : ''), a);
      b.type = 'button';
      b.setAttribute('aria-pressed', String(a === current));
      b.setAttribute('aria-label', 'Picture ' + a);
      b.addEventListener('click', () => {
        for (const other of box.children) { other.classList.remove('is-on'); other.setAttribute('aria-pressed', 'false'); }
        b.classList.add('is-on');
        b.setAttribute('aria-pressed', 'true');
        pick(a);
      });
      box.append(b);
    }
  }

  // ---------- sign-in ----------

  function showSignin() {
    show('signin');
    say('');
    byId('rr-discord').hidden = !config.discord;
    byId('rr-discord').href = A.discordUrl(location.href.split('#')[0]);
    byId('rr-email-form').hidden = !config.email;
    byId('rr-code-form').hidden = true;
    byId('rr-test-form').hidden = !config.test;
    byId('rr-none').hidden = config.discord || config.email || config.test;
  }

  let emailAddress = '';
  byId('rr-email-form').addEventListener('submit', async event => {
    event.preventDefault();
    emailAddress = event.target.email.value.trim();
    const result = await act(() => A.api('/email/start', { email: emailAddress }));
    if (!result) return;
    say('We sent a code to ' + emailAddress + '. Check your inbox (and spam).');
    if (result.testCode) say('Test server: your code is ' + result.testCode);
    byId('rr-email-form').hidden = true;
    byId('rr-code-form').hidden = false;
    byId('rr-code-form').code.focus();
  });
  byId('rr-code-form').addEventListener('submit', async event => {
    event.preventDefault();
    const result = await act(() => A.api('/email/verify', { email: emailAddress, code: event.target.code.value }));
    if (result) afterResult(result);
  });
  byId('rr-code-back').addEventListener('click', () => { showSignin(); });
  byId('rr-test-form').addEventListener('submit', async event => {
    event.preventDefault();
    const result = await act(() => A.api('/dev-login', { name: event.target.name.value }));
    if (result) afterResult(result);
  });

  function afterResult(result) {
    const next = A.handleResult(result);
    if (next === 'signup') showSignup();
    else if (next === 'signed-in') loadHome();
  }

  // Date of birth: three plain drop-downs (Month, Day, Year) instead of the browser's calendar.
  (() => {
    const form = byId('rr-signup-form');
    const names = Array.from({ length: 12 }, (_, i) => new Date(2000, i, 1).toLocaleString(undefined, { month: 'long' }));
    names.forEach((name, i) => form.bmonth.add(new Option(name, String(i + 1).padStart(2, '0'))));
    for (let d = 1; d <= 31; d++) form.bday.add(new Option(String(d), String(d).padStart(2, '0')));
    const thisYear = new Date().getFullYear();
    for (let y = thisYear - 5; y >= thisYear - 100; y--) form.byear.add(new Option(String(y), String(y)));
  })();

  let signupAvatar = '';
  let signupPicture = ''; // data URL of an own picture, uploaded right after the account is made
  byId('rr-signup-pic').addEventListener('change', async event => {
    const file = event.target.files[0];
    event.target.value = '';
    if (!file) return;
    try { signupPicture = await shrinkPicture(file); } catch (error) { say(error.message, true); return; }
    const preview = byId('rr-signup-preview');
    preview.replaceChildren();
    const image = document.createElement('img');
    image.src = signupPicture;
    image.alt = '';
    preview.append(image);
    preview.hidden = false;
    for (const b of byId('rr-signup-avatars').children) { b.classList.remove('is-on'); b.setAttribute('aria-pressed', 'false'); }
    say('Nice picture! Now finish the rest and press Create my account.');
  });
  function showSignup() {
    const ticket = A.signupTicket();
    if (!ticket) return showSignin();
    show('signup');
    say('Almost there! Pick your username.');
    const form = byId('rr-signup-form');
    if (ticket.suggested && !form.username.value) form.username.value = ticket.suggested;
    signupAvatar = config.avatars[0];
    avatarGrid(byId('rr-signup-avatars'), signupAvatar, a => {
      signupAvatar = a;
      signupPicture = '';
      byId('rr-signup-preview').hidden = true;
    });
    form.username.focus();
  }
  byId('rr-signup-form').addEventListener('submit', async event => {
    event.preventDefault();
    const form = event.target;
    const ticket = A.signupTicket();
    if (!ticket) return showSignin();
    const result = await act(() => A.api('/signup', {
      ticket: ticket.ticket, username: form.username.value.trim(),
      birth: form.byear.value + '-' + form.bmonth.value + '-' + form.bday.value, avatar: signupAvatar
    }));
    if (!result) {
      if (/expired|13 or older/.test(status.textContent)) A.clearSignup();
      return;
    }
    A.clearSignup();
    A.handleResult(result);
    if (signupPicture) {
      await act(() => A.api('/picture', { data: signupPicture }));
      signupPicture = '';
    }
    loadHome();
  });
  byId('rr-signup-cancel').addEventListener('click', () => { A.clearSignup(); showSignin(); });

  // ---------- home: friends list ----------

  async function loadHome() {
    const data = await act(() => A.api('/me'));
    if (!data) return;
    drawMe(data);
    for (const b of document.querySelectorAll('#rr-dm-form .race-gif-toggle, #rr-dm-form .race-sticker-toggle')) b.hidden = !config.gifs;
    if (views.settings.hidden) show('home');
    say('');
    const wanted = (location.hash.match(/^#chat=([A-Za-z0-9_]{3,16})$/) || [])[1];
    if (wanted && wanted.toLowerCase() !== peer.toLowerCase()) openChat(wanted, false);
    scheduleMe();
  }

  function scheduleMe() {
    clearTimeout(meTimer);
    if (!document.hidden) meTimer = setTimeout(refreshMe, 12000);
  }
  async function refreshMe() {
    try { drawMe(await A.api('/me')); } catch (error) { if (error.status === 401) return start(); }
    scheduleMe();
  }

  function drawMe(data) {
    me = data;
    setAvatar(byId('rr-my-avatar'), data.user);
    const preview = byId('rr-pic-preview');
    if (preview) setAvatar(preview, data.user);
    byId('rr-pic-remove').hidden = !data.user.pic;
    byId('rr-my-name').textContent = data.user.username;
    // Requests
    const incoming = byId('rr-incoming');
    const outgoing = byId('rr-outgoing');
    incoming.replaceChildren();
    outgoing.replaceChildren();
    for (const r of data.incoming) {
      const li = el('li', 'rr-row');
      li.append(avatarEl(r), el('span', 'rr-name', r.username),
        button('Accept', () => friend('accept', r.username, r.username + ' is now your friend!'), 'btn btn-primary btn-sm'),
        button('Decline', () => friend('decline', r.username)));
      incoming.append(li);
    }
    for (const r of data.outgoing) {
      const li = el('li', 'rr-row');
      li.append(avatarEl(r), el('span', 'rr-name', r.username), el('span', 'rr-small', 'Waiting'),
        button('Cancel', () => friend('cancel', r.username)));
      outgoing.append(li);
    }
    byId('rr-requests').hidden = !data.incoming.length && !data.outgoing.length;
    // Friends
    const list = byId('rr-friend-list');
    list.replaceChildren();
    for (const f of data.friends) {
      const li = el('li');
      const b = el('button', 'rr-friend' + (f.username.toLowerCase() === peer.toLowerCase() ? ' is-open' : ''));
      b.type = 'button';
      b.append(avatarEl(f), el('span', 'rr-name', f.username));
      const dot = el('span', 'rr-dot' + (f.online ? ' is-on' : ''));
      dot.title = f.online ? 'Online' : 'Offline';
      b.append(dot);
      if (f.unread) b.append(el('span', 'rr-unread', f.unread > 99 ? '99+' : String(f.unread)));
      b.setAttribute('aria-label', f.username + (f.online ? ', online' : '') + (f.unread ? ', ' + f.unread + ' new' : ''));
      b.addEventListener('click', () => openChat(f.username, true));
      li.append(b);
      list.append(li);
    }
    if (!data.friends.length) list.append(el('li', 'rr-small', 'No friends yet. Add someone by their username above.'));
    byId('rr-friend-count').textContent = data.friends.length ? '(' + data.friends.length + ')' : '';
    // Blocked (settings)
    const blocked = byId('rr-blocked');
    blocked.replaceChildren();
    for (const b of data.blocked) {
      const li = el('li', 'rr-row');
      li.append(el('span', 'rr-name', b.username), button('Unblock', () => friend('unblock', b.username, b.username + ' is unblocked.')));
      blocked.append(li);
    }
    byId('rr-blocked-box').hidden = !data.blocked.length;
    const unread = data.friends.reduce((n, f) => n + f.unread, 0) + data.incoming.length;
    document.title = (unread ? '(' + unread + ') ' : '') + 'Friends and messages | Riders Rebuilt';
  }

  async function friend(action, username, okText) {
    const data = await act(() => A.api('/friends/' + action, { username }), okText);
    if (data && data.user) drawMe(data);
    return data;
  }

  byId('rr-add-form').addEventListener('submit', async event => {
    event.preventDefault();
    const name = event.target.username.value.trim();
    const data = await friend('request', name);
    if (!data) return;
    event.target.reset();
    const nowFriends = data.friends.some(f => f.username.toLowerCase() === name.toLowerCase());
    const found = [...data.friends, ...data.outgoing].find(f => f.username.toLowerCase() === name.toLowerCase());
    const shown = found ? found.username : name;
    say(nowFriends ? 'You and ' + shown + ' are now friends!' : 'Friend request sent to ' + shown + '.');
  });

  // ---------- private chat ----------

  function openChat(username, push) {
    peer = username;
    lastDmKey = '';
    byId('rr-dm-log').replaceChildren();
    if (push) history.replaceState(null, '', '#chat=' + username);
    byId('rr-chat-empty').hidden = true;
    byId('rr-chat-open').hidden = false;
    views.home.classList.add('has-chat');
    byId('rr-peer-name').textContent = username;
    byId('rr-dm-form').querySelector('.race-input').placeholder = 'Message ' + username + '…';
    for (const b of document.querySelectorAll('.rr-friend')) b.classList.toggle('is-open', b.querySelector('.rr-name').textContent === username);
    loadChat(true);
  }
  function closeChat() {
    peer = '';
    clearTimeout(chatTimer);
    history.replaceState(null, '', location.pathname + location.search);
    byId('rr-chat-empty').hidden = false;
    byId('rr-chat-open').hidden = true;
    views.home.classList.remove('has-chat');
    for (const b of document.querySelectorAll('.rr-friend')) b.classList.remove('is-open');
  }
  byId('rr-chat-back').addEventListener('click', closeChat);

  async function loadChat(focus = false) {
    clearTimeout(chatTimer);
    if (!peer) return;
    const asked = peer;
    try {
      const data = await A.api('/dm/' + encodeURIComponent(asked));
      if (asked !== peer) return;
      drawChat(data);
      if (focus) {
        byId('rr-peer-name').focus({ preventScroll: true });
        if (matchMedia('(max-width: 760px)').matches) byId('rr-chat-open').scrollIntoView({ block: 'start' });
      }
    } catch (error) {
      if (asked !== peer) return;
      say(error.message, true);
      if (error.status === 403 || error.status === 404) { closeChat(); return; }
    }
    if (!document.hidden) chatTimer = setTimeout(loadChat, 4000);
  }

  function drawChat(data) {
    setAvatar(byId('rr-peer-avatar'), data.friend);
    byId('rr-peer-online').textContent = data.friend.online ? '● Online' : '';
    const key = data.messages.map(m => m.id + ':' + JSON.stringify(m.reactions || [])).join('|');
    if (key === lastDmKey) return;
    lastDmKey = key;
    const log = byId('rr-dm-log');
    const nearEnd = log.scrollHeight - log.clientHeight - log.scrollTop < 80;
    const keepEnd = () => { if (nearEnd) log.scrollTop = log.scrollHeight; };
    const old = new Map(Array.from(log.children).map(li => [li.dataset.key, li]));
    const keep = new Set();
    for (const m of data.messages) {
      const version = m.id + ':' + JSON.stringify(m.reactions || []);
      keep.add(String(m.id));
      const current = old.get(String(m.id));
      if (current?.dataset.version === version) continue;
      const li = el('li', m.mine ? 'rr-mine' : '');
      li.dataset.key = String(m.id);
      li.dataset.version = version;
      li.append(el('strong', 'race-author', m.mine ? me.user.username : data.friend.username));
      const sent = new Date(m.t);
      const time = el('time', 'race-message-time', timeFormat.format(sent));
      time.dateTime = sent.toISOString();
      li.append(time);
      if (m.text) li.append(el('span', 'race-text', m.text));
      const gif = m.gif && K.mediaImage(m.gif, 'gif', keepEnd);
      if (gif) li.append(gif);
      const sticker = m.sticker && K.mediaImage(m.sticker, 'sticker', keepEnd);
      if (sticker) li.append(sticker);
      li.append(K.reactionBar(m.reactions, emoji => A.api('/dm-react', { id: m.id, emoji }), !data.blocked));
      if (m.mine) {
        const del = el('button', 'race-mod', 'Delete');
        del.type = 'button';
        del.addEventListener('click', async () => {
          if (!window.confirm('Delete this message for both of you?')) return;
          if (await act(() => A.api('/dm-delete', { id: m.id }))) { lastDmKey = ''; loadChat(); }
        });
        const tools = el('span', 'race-mod-tools');
        tools.append(del);
        li.append(tools);
      }
      if (current) current.replaceWith(li);
      else log.append(li);
    }
    for (const [id, li] of old) if (!keep.has(id)) li.remove();
    if (!data.messages.length) {
      if (!log.querySelector('.race-empty')) log.append(el('li', 'race-empty', 'No messages yet. Say hi!'));
    } else log.querySelector('.race-empty')?.remove();
    keepEnd();
  }

  // Composer: text, emoji, GIFs, stickers.
  (() => {
    const form = byId('rr-dm-form');
    const input = form.querySelector('.race-input');
    const send = form.querySelector('.race-send');
    const count = form.querySelector('.race-count');
    const emojiBox = form.querySelector('.race-emoji');
    const gifBox = form.querySelector('.race-gifs:not(.race-stickers)');
    const stickerBox = form.querySelector('.race-stickers');
    const update = () => {
      const n = [...input.value].length;
      count.textContent = n > 900 ? n + ' / 1000' : '';
      send.disabled = !input.value.trim() || n > 1000;
    };
    input.addEventListener('input', update);
    update();
    const closeAll = () => { emojiBox.hidden = true; gifBox.hidden = true; stickerBox.hidden = true; };
    async function post(body) {
      if (!peer) return false;
      const asked = peer;
      send.disabled = true;
      const data = await act(() => A.api('/dm/' + encodeURIComponent(asked), body));
      update();
      if (!data) return false;
      if (asked === peer) { drawChat(data); const log = byId('rr-dm-log'); log.scrollTop = log.scrollHeight; }
      return true;
    }
    form.addEventListener('submit', async event => {
      event.preventDefault();
      if (send.disabled) return;
      if (await post({ text: input.value })) { input.value = ''; closeAll(); update(); input.focus(); }
    });
    for (const emoji of EMOJI) {
      const b = el('button', '', emoji);
      b.type = 'button';
      b.setAttribute('aria-label', 'Add ' + emoji);
      b.addEventListener('click', () => {
        input.setRangeText(emoji, input.selectionStart ?? input.value.length, input.selectionEnd ?? input.value.length, 'end');
        update();
        input.focus();
      });
      emojiBox.querySelector('.race-emoji-grid').append(b);
    }
    form.querySelector('.race-emoji-toggle').addEventListener('click', () => {
      const showIt = emojiBox.hidden;
      closeAll();
      emojiBox.hidden = !showIt;
    });
    const search = async (kind, q) => (await A.api('/media?kind=' + kind + '&q=' + encodeURIComponent(q))).items;
    const pick = (kind, id) => post({ [kind]: id });
    const gifs = K.mediaPicker(gifBox, 'gif', search, pick);
    const stickers = K.mediaPicker(stickerBox, 'sticker', search, pick);
    form.querySelector('.race-gif-toggle').addEventListener('click', () => { const s = gifBox.hidden; closeAll(); if (s) gifs.open(); });
    form.querySelector('.race-sticker-toggle').addEventListener('click', () => { const s = stickerBox.hidden; closeAll(); if (s) stickers.open(); });
    form.addEventListener('keydown', event => { if (event.key === 'Escape') closeAll(); });
  })();

  // Chat menu
  function closeMenu() { document.querySelector('.rr-menu')?.removeAttribute('open'); }
  byId('rr-remove').addEventListener('click', async () => {
    closeMenu();
    if (!window.confirm('Remove ' + peer + ' from your friends?')) return;
    const name = peer;
    if (await friend('remove', name, name + ' was removed from your friends.')) closeChat();
  });
  byId('rr-block').addEventListener('click', async () => {
    closeMenu();
    if (!window.confirm('Block ' + peer + '? They can’t message you or send you friend requests.')) return;
    const name = peer;
    if (await friend('block', name, name + ' is blocked.')) closeChat();
  });
  byId('rr-report').addEventListener('click', async () => {
    closeMenu();
    const reason = window.prompt('What happened? (optional) The Game Dev will see your recent messages with ' + peer + '.');
    if (reason === null) return;
    const name = peer;
    if (await act(() => A.api('/report', { username: name, reason, block: true }), 'Thanks. ' + name + ' is reported and blocked.')) {
      closeChat();
      refreshMe();
    }
  });

  // ---------- settings ----------

  byId('rr-settings-open').addEventListener('click', () => {
    show('settings');
    say('');
    avatarGrid(byId('rr-settings-avatars'), me.user.pic ? '' : me.user.avatar, async a => {
      // Picking an emoji also takes away an uploaded picture.
      let data = await act(() => A.api('/settings', { avatar: a }), 'Picture saved.');
      if (data && data.user.pic) data = await act(() => A.api('/picture', { remove: true }), 'Picture saved.');
      if (data) drawMe(data);
    });
    byId('rr-rename-form').username.value = me.user.username;
    byId('rr-show-online').checked = me.user.showOnline;
    byId('rr-settings-title').focus();
  });
  // Own picture: cut to a centred square, shrunk to 128 x 128 here in the browser (a few KB), as a data URL.
  async function shrinkPicture(file) {
    if (!/^image\/(png|jpeg|webp|gif)$/.test(file.type) || file.size > 15 * 1024 * 1024) {
      throw new Error('Pick a PNG, JPEG, WebP or GIF picture (up to 15 MB).');
    }
    let bitmap;
    try { bitmap = await createImageBitmap(file); } catch { throw new Error('That picture could not be opened. Try another one.'); }
    const side = Math.min(bitmap.width, bitmap.height);
    const canvas = document.createElement('canvas');
    canvas.width = canvas.height = 128;
    const g = canvas.getContext('2d');
    g.imageSmoothingQuality = 'high';
    g.drawImage(bitmap, (bitmap.width - side) / 2, (bitmap.height - side) / 2, side, side, 0, 0, 128, 128);
    const toBlob = (type, q) => new Promise(resolve => canvas.toBlob(resolve, type, q));
    let blob = await toBlob('image/webp', 0.85);
    if (!blob || blob.type !== 'image/webp') blob = await toBlob('image/jpeg', 0.85);
    return new Promise((resolve, reject) => {
      const reader = new FileReader();
      reader.onload = () => resolve(reader.result);
      reader.onerror = () => reject(new Error('That picture could not be opened. Try another one.'));
      reader.readAsDataURL(blob);
    });
  }
  byId('rr-pic-file').addEventListener('change', async event => {
    const file = event.target.files[0];
    event.target.value = '';
    if (!file) return;
    say('Uploading your picture…');
    let dataUrl;
    try { dataUrl = await shrinkPicture(file); } catch (error) { say(error.message, true); return; }
    const data = await act(() => A.api('/picture', { data: dataUrl }), 'Picture saved.');
    if (data) {
      drawMe(data);
      for (const b of byId('rr-settings-avatars').children) { b.classList.remove('is-on'); b.setAttribute('aria-pressed', 'false'); }
    }
  });
  byId('rr-pic-remove').addEventListener('click', async () => {
    const data = await act(() => A.api('/picture', { remove: true }), 'Picture removed.');
    if (data) { drawMe(data); byId('rr-settings-open').click(); say('Picture removed.'); }
  });

  byId('rr-settings-close').addEventListener('click', () => { show('home'); say(''); });
  byId('rr-rename-form').addEventListener('submit', async event => {
    event.preventDefault();
    const data = await act(() => A.api('/settings', { username: event.target.username.value.trim() }), 'Username saved.');
    if (data) drawMe(data);
  });
  byId('rr-show-online').addEventListener('change', async event => {
    const data = await act(() => A.api('/settings', { showOnline: event.target.checked }), 'Saved.');
    if (data) drawMe(data);
  });
  byId('rr-signout').addEventListener('click', async () => {
    await act(() => A.api('/signout', {}));
    A.setSession('');
    closeChat();
    start();
  });
  byId('rr-signout-all').addEventListener('click', async () => {
    if (!window.confirm('Sign out on every phone, PC and browser?')) return;
    await act(() => A.api('/signout-everywhere', {}));
    A.setSession('');
    closeChat();
    start();
  });
  byId('rr-delete').addEventListener('click', async () => {
    const typed = window.prompt('This deletes your account, friends and messages for good. Type your username to confirm.');
    if (!typed) return;
    if (await act(() => A.api('/delete', { confirm: typed }))) {
      A.setSession('');
      closeChat();
      start();
      say('Your account is deleted.');
    }
  });

  document.addEventListener('visibilitychange', () => {
    if (document.hidden || !A.signedIn()) return;
    refreshMe();
    if (peer) loadChat();
  });

  // ---------- start ----------

  async function start() {
    clearTimeout(meTimer);
    clearTimeout(chatTimer);
    const loginResult = await A.ready;
    if (loginResult === 'cancelled') say('Sign-in was cancelled.');
    else if (loginResult?.startsWith?.('error:')) say(loginResult.slice(6), true);
    try {
      config = await A.api('/config');
    } catch (error) {
      say(error.message, true);
      return;
    }
    if (A.signedIn()) return loadHome();
    if (A.signupTicket()) return showSignup();
    showSignin();
    if (loginResult === 'cancelled') say('Sign-in was cancelled.');
  }
  start();
})();
