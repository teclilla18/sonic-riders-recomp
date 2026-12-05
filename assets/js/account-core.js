// Riders account session, shared by the Race Room and the Friends page.
// The session is a random token kept in this browser (localStorage) and sent as X-Session.
// Sign-in comes back to the page as #rr-login=<one-time code>; it is swapped for a session here.
(() => {
  'use strict';
  const KEY = 'riders-account-session';
  const SIGNUP = 'riders-account-signup';
  const holder = document.querySelector('[data-api]');
  let base = holder ? holder.dataset.api : '';
  try {
    const override = new URLSearchParams(location.search).get('api');
    if (override && /^(localhost|127\.0\.0\.1)$/.test(location.hostname)) base = override;
  } catch {}

  const store = {
    get(k) { try { return localStorage.getItem(k) || ''; } catch { return ''; } },
    set(k, v) { try { if (v) localStorage.setItem(k, v); else localStorage.removeItem(k); } catch {} }
  };
  const listeners = [];

  async function api(path, data, options = {}) {
    const init = {
      headers: {},
      credentials: 'omit',
      referrerPolicy: 'no-referrer',
      signal: AbortSignal.timeout(options.timeout || 10000)
    };
    const token = store.get(KEY);
    if (token) init.headers['X-Session'] = token;
    // The Game Dev's browser (key saved by the Race Room) may use reserved usernames.
    const devKey = store.get('riders-race-dev-key');
    if (devKey) init.headers['X-Dev-Key'] = devKey;
    if (data !== undefined) {
      init.method = 'POST';
      init.headers['Content-Type'] = 'application/json';
      init.body = JSON.stringify(data);
    }
    let response;
    try {
      response = await fetch(base + '/acct' + path, init);
    } catch {
      throw Object.assign(new Error('Could not reach the server. Check your connection and try again.'), { status: 0 });
    }
    const result = await response.json().catch(() => ({}));
    if (response.status === 401 && token) setSession('');
    if (!response.ok) throw Object.assign(new Error(result.error || 'Something went wrong.'), { status: response.status });
    return result;
  }

  function setSession(token) {
    store.set(KEY, token);
    for (const fn of listeners) fn(Boolean(token));
  }

  // A sign-in result: { session } signs in; { signup, suggested } needs a username first (Friends page).
  function handleResult(result) {
    if (result.session) {
      setSession(result.session);
      return 'signed-in';
    }
    if (result.signup) {
      try { sessionStorage.setItem(SIGNUP, JSON.stringify({ ticket: result.signup, suggested: result.suggested || '' })); } catch {}
      return 'signup';
    }
    return 'error';
  }

  const ready = (async () => {
    const match = location.hash.match(/^#rr-login=([A-Za-z0-9_-]{20,80})$/);
    const cancelled = /^#rr-login-error=/.test(location.hash);
    if (!match && !cancelled) return null;
    history.replaceState(null, '', location.pathname + location.search);
    if (cancelled) return 'cancelled';
    try {
      return handleResult(await api('/exchange', { code: match[1] }));
    } catch (error) {
      return 'error:' + error.message;
    }
  })();

  window.RRAccount = {
    base: () => base,
    api,
    ready,
    signedIn: () => Boolean(store.get(KEY)),
    token: () => store.get(KEY),
    setSession,
    handleResult,
    signupTicket() {
      try { return JSON.parse(sessionStorage.getItem(SIGNUP) || 'null'); } catch { return null; }
    },
    clearSignup() { try { sessionStorage.removeItem(SIGNUP); } catch {} },
    onChange(fn) { listeners.push(fn); },
    discordUrl(back) { return base + '/acct/discord/start?back=' + encodeURIComponent(back || location.href.split('#')[0]); }
  };
})();
