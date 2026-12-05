// Shared chat pieces for the Race Room and direct messages: emoji reactions under messages,
// a quick reaction picker, and the GIF / sticker picker (both from GIPHY, through our server).
(() => {
  'use strict';
  const QUICK = ['👍', '❤️', '😂', '😮', '😢', '🔥', '🏁', '🏆'];
  const MORE = ['😀', '😁', '🤣', '😅', '😎', '🤩', '🥳', '😏', '🤔', '🙄', '😴', '🥺', '😭', '😡', '🤯', '😱',
    '🫡', '🙏', '👏', '🙌', '💪', '🤝', '👋', '✌️', '🤞', '👀', '💯', '✅', '❌', '⚡', '💨', '🌀', '💍', '⭐',
    '🌟', '💙', '💛', '💚', '💜', '🖤', '🥇', '🥈', '🥉', '🎮', '🕹️', '🚀', '🌪️', '🦔', '🦊', '🦅', '🐺', '🐱',
    '🤖', '🎉', '💀', '🤡', '🫠', '😤', '🙃', '😇'];

  function giphyUrl(id) {
    return /^[A-Za-z0-9]{5,40}$/.test(id) ? 'https://media.giphy.com/media/' + id + '/200.webp' : '';
  }

  // <img> for a GIF or a sticker in a message. `onload` lets a chat log keep itself scrolled to the end.
  function mediaImage(item, kind, onload) {
    const url = item && giphyUrl(item.id);
    if (!url) return null;
    const image = document.createElement('img');
    image.className = kind === 'sticker' ? 'rr-sticker' : 'race-gif';
    image.src = url;
    image.alt = kind === 'sticker' ? 'Sticker' : 'GIF';
    image.loading = 'lazy';
    image.referrerPolicy = 'no-referrer';
    const height = kind === 'sticker' ? 110 : 120;
    image.width = Math.round(item.w * (height / item.h)) || height;
    image.height = height;
    if (onload) image.addEventListener('load', onload, { once: true });
    return image;
  }

  let openPop = null;
  function closePop() {
    if (openPop) { openPop.remove(); openPop = null; }
  }
  document.addEventListener('click', event => {
    if (openPop && !openPop.contains(event.target) && !event.target.closest('.rr-react-add')) closePop();
  });
  document.addEventListener('keydown', event => { if (event.key === 'Escape') closePop(); });

  // Emoji picker popover under `anchor`; calls pick(emoji).
  function emojiPop(anchor, pick) {
    const wasOpen = openPop && openPop.previousElementSibling === anchor;
    closePop();
    if (wasOpen) return;
    const pop = document.createElement('div');
    pop.className = 'rr-react-pop';
    pop.setAttribute('role', 'dialog');
    pop.setAttribute('aria-label', 'Pick a reaction');
    const grid = (list, cls) => {
      const box = document.createElement('div');
      box.className = cls;
      for (const emoji of list) {
        const button = document.createElement('button');
        button.type = 'button';
        button.textContent = emoji;
        button.setAttribute('aria-label', 'React with ' + emoji);
        button.addEventListener('click', () => { closePop(); pick(emoji); });
        box.append(button);
      }
      return box;
    };
    const more = grid(MORE, 'rr-react-more');
    more.hidden = true;
    const toggle = document.createElement('button');
    toggle.type = 'button';
    toggle.className = 'rr-react-toggle';
    toggle.textContent = 'More emoji';
    toggle.addEventListener('click', () => {
      more.hidden = !more.hidden;
      toggle.textContent = more.hidden ? 'More emoji' : 'Fewer emoji';
    });
    pop.append(grid(QUICK, 'rr-react-quick'), toggle, more);
    anchor.after(pop);
    openPop = pop;
    pop.querySelector('button').focus();
  }

  // The reaction row under a message: one chip per emoji (yours highlighted) and a "+" to add one.
  // react(emoji) must return a promise of the new reactions list [{ e, n, mine }].
  function reactionBar(reactions, react, enabled = true) {
    const bar = document.createElement('div');
    bar.className = 'rr-reactions';
    const draw = list => {
      bar.replaceChildren();
      for (const { e, n, mine } of list || []) {
        const chip = document.createElement('button');
        chip.type = 'button';
        chip.className = 'rr-chip' + (mine ? ' is-mine' : '');
        chip.setAttribute('aria-pressed', String(Boolean(mine)));
        chip.setAttribute('aria-label', e + ' ' + n + (mine ? ', you reacted. Tap to take it back.' : '. Tap to react too.'));
        chip.disabled = !enabled;
        const emoji = document.createElement('span');
        emoji.textContent = e;
        const count = document.createElement('span');
        count.className = 'rr-chip-n';
        count.textContent = n;
        chip.append(emoji, count);
        chip.addEventListener('click', () => send(e));
        bar.append(chip);
      }
      if (!enabled) return;
      const add = document.createElement('button');
      add.type = 'button';
      add.className = 'rr-react-add';
      add.setAttribute('aria-label', 'Add a reaction');
      add.title = 'Add a reaction';
      add.textContent = '☺+';
      add.addEventListener('click', () => emojiPop(add, send));
      bar.append(add);
    };
    let busy = false;
    async function send(emoji) {
      if (busy) return;
      busy = true;
      try {
        const result = await react(emoji);
        if (result?.reactions) draw(result.reactions);
      } catch (error) {
        bar.dataset.error = error.message || 'Could not react.';
        setTimeout(() => delete bar.dataset.error, 2500);
      } finally {
        busy = false;
      }
    }
    draw(reactions);
    if (!reactions?.length) bar.classList.add('is-empty');
    return bar;
  }

  // GIF or sticker picker inside `box` (search field, grid, note). search(kind, q) -> [{ id, title }],
  // pick(kind, id) -> promise (true when sent). Returns { open(), close() }.
  function mediaPicker(box, kind, search, pick) {
    const input = box.querySelector('input');
    const grid = box.querySelector('.race-gif-grid');
    const note = box.querySelector('.race-gif-note');
    const word = kind === 'sticker' ? 'stickers' : 'GIFs';
    let timer;
    let query = null;
    async function load() {
      const q = input.value.trim();
      if (q === query) return;
      query = q;
      note.textContent = 'Loading ' + word + '…';
      try {
        const items = await search(kind, q);
        if (query !== q) return;
        grid.replaceChildren();
        for (const item of items) {
          const button = document.createElement('button');
          button.type = 'button';
          button.title = item.title || word;
          const image = document.createElement('img');
          image.src = giphyUrl(item.id);
          image.alt = item.title || word;
          image.loading = 'lazy';
          image.referrerPolicy = 'no-referrer';
          button.append(image);
          button.addEventListener('click', async () => {
            button.disabled = true;
            try { if (await pick(kind, item.id)) box.hidden = true; } finally { button.disabled = false; }
          });
          grid.append(button);
        }
        note.textContent = items.length ? '' : 'No ' + word + ' found. Try another word.';
      } catch (error) {
        query = null;
        note.textContent = error.message || word + ' did not load. Try again.';
      }
    }
    input.addEventListener('input', () => { clearTimeout(timer); timer = setTimeout(load, 450); });
    input.addEventListener('keydown', event => {
      if (event.key === 'Enter') { event.preventDefault(); clearTimeout(timer); load(); }
    });
    return {
      open() { box.hidden = false; load(); input.focus(); },
      close() { box.hidden = true; }
    };
  }

  window.RRChat = { QUICK, MORE, giphyUrl, mediaImage, reactionBar, emojiPop, mediaPicker };
})();
