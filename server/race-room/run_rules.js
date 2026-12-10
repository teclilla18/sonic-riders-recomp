// Time-trial leaderboards: the rules a run record must pass (tier 1, trust-based) and the small helpers the
// boards use. Pure functions with no storage, so `node test_boards.mjs` can test every rule directly.
//
// A record is the JSON the game writes when a Time Attack run finishes (schema 1, docs/notes/leaderboards.md).
// checkRun() answers one of:
//   { error }                      the record is broken: refused, nothing is stored
//   { run, status, reason }        stored; status is 'auto_accepted', 'pending_review' or 'rejected'

export const SCHEMA = 1;
export const FPS = 60;                       // deterministic mode: game logic always runs at 60 steps a second
export const LAPS = 3;                       // Time Attack is three laps
export const MIN_FRAMES = 20 * FPS;          // nothing in the game finishes three laps in under 20 seconds
export const MAX_FRAMES = 30 * 60 * FPS;     // half an hour
export const MAX_INPUT_BYTES = 256 * 1024;   // compressed input log, after base64 decoding
export const MAX_AGE = 90 * 24 * 3600 * 1000; // an offline queue may upload late, but not forever
export const RULESETS = ['vanilla', 'rebuilt'];
export const GEAR_TYPES = ['board', 'skate', 'bike'];
export const PLATFORMS = ['windows', 'linux', 'android', 'switch', 'switch2', 'ios', 'macos'];

// Stage numbers are the game's own (1-16). 15 is a boss stage, not a race track.
export const TRACKS = [
  [1, 'Metal City'], [2, 'Splash Canyon'], [3, 'Egg Factory'], [4, 'Green Cave'], [5, 'Sand Ruins'],
  [6, 'Babylon Garden'], [7, 'Digital Dimension'], [8, 'SEGA Carnival'], [9, 'Night Chase'], [10, 'Red Canyon'],
  [11, 'Ice Factory'], [12, 'White Cave'], [13, 'Dark Desert'], [14, 'Sky Road'], [16, 'SEGA Illusion']
].map(([id, name]) => ({ id, name }));
export const CHARACTERS = ['Sonic', 'Tails', 'Knuckles', 'Amy', 'Jet', 'Storm', 'Wave', 'Dr. Eggman', 'Cream', 'Rouge',
  'Shadow', 'Super Sonic', 'NiGHTS', 'AiAi', 'Ulala', 'E-10000G', 'E-10000R'];
export const MAX_GEAR = 63;

// Flags that take a run off the boards, with the words the player sees.
const BAD_FLAGS = [
  ['mods', 'A mod that changes the game was on.'],
  ['cheats', 'A cheat option was on.'],
  ['speed_changed', 'The game speed was changed.'],
  ['savestate', 'A save state was used.']
];
// Riders Rebuilt gameplay options: any of them on puts the run on the Rebuilt board.
export const OPTIONS = ['ring_cap_999', 'auto_spin', 'boost_hold', 'ring_replenish', 'super_classic', 'super_flight'];

export function framesToMs(frames) {
  return Math.round(frames * 1000 / FPS);
}
// 5423 -> "1:30.38". Hundredths are cut off, never rounded up: the game's own clock does the same, so the
// board shows the time the player saw (12313 steps is 3'25"21 in the game and 3:25.21 here).
export function formatTime(frames) {
  const cs = Math.floor(frames * 100 / FPS);
  const m = Math.floor(cs / 6000), s = Math.floor(cs / 100) % 60, c = cs % 100;
  return m + ':' + String(s).padStart(2, '0') + '.' + String(c).padStart(2, '0');
}
export function trackName(id) {
  return TRACKS.find(t => t.id === id)?.name || 'Track ' + id;
}

const isInt = (v, lo, hi) => Number.isInteger(v) && v >= lo && v <= hi;
const isObj = v => v !== null && typeof v === 'object' && !Array.isArray(v);

// builds: Map of version -> true (allowed) / false (refused). minFrames: the admin's minimum for this board, or 0.
export function checkRun(record, { now = Date.now(), builds = new Map(), minFrames = 0 } = {}) {
  const bad = error => ({ error });
  if (!isObj(record)) return bad('The run record is not readable.');
  if (record.schema !== SCHEMA) return bad('This game version writes run records this server does not know. Update the game.');
  if (typeof record.run_id !== 'string' || !/^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/.test(record.run_id)) return bad('The run has no valid id.');
  if (record.mode !== 'time_attack') return bad('Only Time Attack runs count.');
  if (!TRACKS.some(t => t.id === record.track)) return bad('Unknown track.');
  if (!isInt(record.character, 0, CHARACTERS.length - 1)) return bad('Unknown character.');
  if (!isInt(record.gear, 0, MAX_GEAR)) return bad('Unknown gear.');
  if (!GEAR_TYPES.includes(record.gear_type)) return bad('Unknown gear type.');
  if (!RULESETS.includes(record.ruleset)) return bad('Unknown ruleset.');
  if (record.laps !== LAPS) return bad('Only ' + LAPS + '-lap runs count.');
  if (!isInt(record.time_frames, 1, MAX_FRAMES)) return bad('The time is not valid.');
  const laps = record.laps_frames;
  if (!Array.isArray(laps) || laps.length !== LAPS || !laps.every(l => isInt(l, 1, MAX_FRAMES))) return bad('The lap times are not valid.');
  if (laps.reduce((a, b) => a + b, 0) !== record.time_frames) return bad('The lap times do not add up to the total.');
  if (record.time_ms !== undefined && Math.abs(record.time_ms - framesToMs(record.time_frames)) > 1) return bad('The time in milliseconds does not match the frames.');
  const build = record.build;
  if (!isObj(build) || typeof build.version !== 'string' || !/^[A-Za-z0-9._+-]{1,48}$/.test(build.version)) return bad('The run has no valid game version.');
  if (!PLATFORMS.includes(build.platform)) return bad('Unknown platform.');
  if (build.commit !== undefined && !/^[0-9a-f]{0,40}$/.test(String(build.commit))) return bad('The run has no valid build id.');
  const finished = Date.parse(record.finished_at);
  if (!Number.isFinite(finished)) return bad('The run has no valid date.');
  if (finished > now + 10 * 60 * 1000) return bad('The run is dated in the future. Check the clock on your device.');
  if (now - finished > MAX_AGE) return bad('This run is too old to upload.');
  const flags = record.flags, options = record.options;
  if (!isObj(flags) || !isObj(options)) return bad('The run record is missing its flags.');
  for (const key of [...BAD_FLAGS.map(f => f[0]), 'deterministic']) if (typeof flags[key] !== 'boolean') return bad('The run record is missing its flags.');
  for (const key of OPTIONS) if (typeof options[key] !== 'boolean') return bad('The run record is missing its options.');
  const wanted = OPTIONS.some(key => options[key]) ? 'rebuilt' : 'vanilla';
  if (record.ruleset !== wanted) return bad('The ruleset does not match the options that were on.');
  let input = null;
  if (record.input !== undefined) {
    const i = record.input;
    if (!isObj(i) || i.format !== 'SRINPUT1' || i.encoding !== 'deflate+base64' || typeof i.data !== 'string' ||
        !/^[0-9a-f]{64}$/.test(String(i.sha256)) || !isInt(i.frames, 1, MAX_FRAMES * 2)) return bad('The input log is not valid.');
    if (!/^[A-Za-z0-9+/]*={0,2}$/.test(i.data) || i.data.length > Math.ceil(MAX_INPUT_BYTES / 3) * 4) return bad('The input log is too big.');
    if (i.frames < record.time_frames) return bad('The input log is shorter than the run.');
    input = { data: i.data, sha256: i.sha256, frames: i.frames };
  }

  const run = {
    run_uuid: record.run_id, track: record.track, character: record.character, gear: record.gear, gtype: record.gear_type,
    ruleset: record.ruleset, mode: record.mode, time_frames: record.time_frames, time_ms: framesToMs(record.time_frames),
    laps: laps.slice(), build: build.version, commit: String(build.commit || ''), platform: build.platform,
    flags: Object.fromEntries(Object.entries(flags).filter(([, v]) => typeof v === 'boolean').slice(0, 16)),
    options: Object.fromEntries(OPTIONS.map(key => [key, options[key]])), finished_at: finished, input
  };

  // From here on the record is well formed: it is stored, and the status says whether it counts.
  const reject = reason => ({ run, status: 'rejected', reason });
  for (const [key, words] of BAD_FLAGS) if (flags[key]) return reject(words);
  if (!flags.deterministic) return reject('The run was not played in the fixed-timing mode that uploads use.');
  if (record.time_frames < Math.max(MIN_FRAMES, minFrames)) return reject('The time is faster than this track allows.');
  if (builds.get(build.version) === false) return reject('Runs from game version ' + build.version + ' are not accepted. Update the game.');
  if (builds.get(build.version) !== true) return { run, status: 'pending_review', reason: 'Waiting: game version ' + build.version + ' is not on the approved list yet.' };
  return { run, status: 'auto_accepted', reason: '' };
}

// Which runs count on the boards.
export const COUNTED = ['auto_accepted', 'verified'];

// The fastest counted run of a list (ties: the one finished first). Used for a player's personal best.
export function bestRun(runs) {
  let best = null;
  for (const run of runs) {
    if (!COUNTED.includes(run.status)) continue;
    if (!best || run.time_frames < best.time_frames || (run.time_frames === best.time_frames && run.finished_at < best.finished_at)) best = run;
  }
  return best;
}

// Standard competition ranking over rows sorted fastest first: equal times share a rank (1, 2, 2, 4).
export function withRanks(rows) {
  let rank = 0, last = null;
  return rows.map((row, index) => {
    if (row.time_frames !== last) { rank = index + 1; last = row.time_frames; }
    return { ...row, rank };
  });
}
