# Race Room server

The live chat and race lobbies behind the website's Race Room page (`race-room.html` on the `gh-pages` branch).
It is a Cloudflare Worker with one Durable Object (`RaceRoom`, SQLite storage), on Cloudflare's free plan.

- `worker.js`: the server (chat, names, GIF and sticker search, emoji reactions, lobbies, Game Dev tools).
- `accounts.js`: Riders accounts (Durable Object `Accounts`, SQLite): sign-in with Discord or an email code,
  usernames, friends, private messages between friends (reactions, GIFs, stickers), block, report. The website
  page is `friends.html`. Plan: `RIDERS-ONLINE-ROADMAP.md` on the `claude/online-accounts-plan` branch.
- `boards.js`: Time Attack leaderboards (Durable Object `Boards`, SQLite): linking a game with a short code, run
  uploads, personal bests and ranks, privacy opt-ins, Game Dev tools, Discord personal-best posts. Rules in
  `run_rules.js`. The website page is `leaderboards.html`. Notes: `docs/notes/leaderboards.md`.
- `test_boards.mjs`: `node test_boards.mjs` checks all of that through the Worker's routes.
- `dev_server.mjs`: `node dev_server.mjs 8787 --seed` runs the whole Worker in Node (in memory, test sign-in
  on) for trying the website pages without Cloudflare.
- `media.js`: GIPHY GIFs and stickers, and emoji reaction rules, shared by both.
- `filter.js`: link filter, text cleaning and name rules. The page has a small copy of `hasLink()` only to grey out
  Send early; this server is the one that refuses links.
- `test_filter.mjs`: `node test_filter.mjs` checks the filter and name rules.
- `test_messages.mjs`: `node test_messages.mjs` checks ownership, editing, and deletion through the Worker routes.
- `test_accounts.mjs`: `node test_accounts.mjs` checks sign-up, email codes, friends, messages, reactions, blocks,
  reports, deletion, and Race Room reactions / account names (Node 22+, uses `node:sqlite`).
- `wrangler.json`: Worker name `riders-rebuilt-race-room`, Durable Object binding `RACE_ROOM`.

What it keeps: public chat (last 100 messages, 30 minutes), lobbies (30 minutes, 60 messages each), chosen names
(a week; unnamed riders a day), mutes (until "Unmute everyone"). A rider is a random browser ID; IP addresses are
only kept hashed, for rate limits and mutes. Reactions are kept on the message they belong to.

Accounts keep: username, picture, age group (13-15, 16-17, 18+; never the birth date), a salted hash of the email
or the Discord user id, friends, requests, blocks, private messages (180 days), reports (a year). Under 13 can't
make an account. Links in private messages only between adults whose account is a week old. Reports (with the
last 30 messages of that chat) are read with the Game Dev key: `GET /acct/reports` with header `X-Dev-Key`.

## Secrets (never in this folder)

- `DEV_KEY`: the Game Dev's key. With it, a browser shows as **Game Dev** (gold), can edit or delete the Game Dev messages it posted, and can moderate rider messages.
  Sign in once per browser: open `race-room.html#dev` and paste the key.
- `GIPHY_KEY`: a GIPHY API key (developers.giphy.com, "Create an App", choose API). Without it the GIF and sticker
  buttons hide. The same key gives stickers.
- `DISCORD_CLIENT_ID`, `DISCORD_CLIENT_SECRET`: "Sign in with Discord". At discord.com/developers/applications:
  New Application, then OAuth2: copy the Client ID and reset/copy the Client Secret, and add the redirect
  `https://riders-rebuilt-race-room.riders-rebuilt.workers.dev/acct/discord/callback`. Without them the button hides.
- `RESEND_KEY`, `MAIL_FROM`: email sign-in codes through resend.com (free plan). `MAIL_FROM` is the sender, for
  example `Riders Rebuilt <login@your-domain>` (Resend needs a domain you own for real sending). Without them the
  email form hides.
- `DISCORD_PB_WEBHOOK_URL`: the Discord webhook for leaderboard personal-best posts. Without it nothing is
  posted. Example names for local use are in `.dev.vars.example`.
- `EMAIL_SALT` (optional): any long random text; emails are kept only as a salted hash.
- `DEV_LOGIN`: only for local tests (`.dev.vars`: `DEV_LOGIN=1`). It adds a "Test sign-in" and shows email codes
  on screen. **Never set it on the live server.**

Set or change them with `npx wrangler@4 secret put DEV_KEY` (and `GIPHY_KEY`); wrangler asks for the value.

## Test locally

```
npx wrangler@4 dev --port 8787 --var DEV_KEY:<any test key>
```

Then, from the `gh-pages` worktree, `py -3 tools/preview.py` and open
`http://localhost:8018/sonic-riders-recomp/race-room.html?api=http://localhost:8787` (the `?api=` override only
works on localhost). Add `--var GIPHY_KEY:<key>` to try GIFs.

## Deploy

```
npx wrangler@4 login      # once per PC, opens the browser
npx wrangler@4 deploy     # prints https://riders-rebuilt-race-room.<account>.workers.dev
```

The page reads the server address from `data-api` on `#race-room` in `src/pages/race-room.html` (gh-pages).
Allowed page origins are `ORIGINS` at the top of `worker.js`.

Logs: `npx wrangler@4 tail` while it runs, or the Cloudflare dashboard (observability is on).

## Free plan limits

Each open page asks for news every 4 s (8 s when quiet, none while the tab is hidden). The free plan allows
100,000 requests a day, about 110 hours of open tabs a day. If that runs out, raise the delays in `schedule()` in
the page's `assets/js/race-room.js`.
