// Pure scoring rules. No React, no storage, no network.

export const INNINGS = ['A1', 'A2', 'B1', 'B2'];
export const UNDO_LIMIT = 3;

const batter = (n = '') => ({ n, r: 0, b: 0 });
const bowler = (n = '') => ({ n, balls: 0, r: 0, w: 0 });

export const fresh = () => ({
  teams: { A: 'Jaffna College', B: 'Opponent' },
  squads: { A: [], B: [] },
  cur: 'A1',
  slots: { A1: { r: 0, w: 0 }, A2: { r: 0, w: 0 }, B1: { r: 0, w: 0 }, B2: { r: 0, w: 0 } },
  extras: 0,
  balls: 0, // legal balls this innings
  day: 0, // legal balls today
  bat: [batter(), batter()],
  s: 0, // striker index
  bw: bowler(),
  bws: {}, // figures of other bowlers this innings
  lastOver: '', // who bowled the last completed over, and so cannot bowl the next
  out: { A1: [], A2: [], B1: [], B2: [] },
});

export const overs = (balls) => `${Math.floor(balls / 6)}.${balls % 6}`;
export const battingTeam = (S) => S.cur[0];
export const bowlingTeam = (S) => (S.cur[0] === 'A' ? 'B' : 'A');

export function missing(S) {
  const m = [];
  if (!S.bat[0].n) m.push({ field: 'bat0', label: 'Batsman 1' });
  if (!S.bat[1].n) m.push({ field: 'bat1', label: 'Batsman 2' });
  if (!S.bw.n) m.push({ field: 'bowler', label: 'Bowler' });
  else if (needsNewBowler(S)) m.push({ field: 'bowler', label: 'a new bowler' });
  return m;
}

// Players who can be chosen for batting slot i.
export const batterOptions = (S, i) =>
  S.squads[battingTeam(S)].filter((n) => n !== S.bat[1 - i].n && !S.out[S.cur].includes(n));

export const needsNewBowler = (S) => Boolean(S.bw.n) && S.bw.n === S.lastOver;

export const bowlerOptions = (S) => S.squads[bowlingTeam(S)].filter((n) => n !== S.lastOver);

const swap = (S) => { S.s = 1 - S.s; };

function legalBall(S) {
  S.balls += 1;
  S.day += 1;
  S.bw.balls += 1;
  if (S.balls % 6 === 0) S.lastOver = S.bw.n;
}

// Runs first, then the change of ends. An odd run off the last ball
// cancels out, so the same batsman faces the next over.
function changeEnds(S, runs) {
  if (runs % 2) swap(S);
  if (S.balls % 6 === 0) swap(S);
}

const clamp = (v, max) => Math.max(0, Math.min(max, v));

// "3" or "3.2" -> legal balls, or null when it is not a valid over count.
export function parseOvers(text) {
  const m = /^\s*(\d{1,3})(?:\.([0-5]))?\s*$/.exec(String(text));
  return m ? Number(m[1]) * 6 + Number(m[2] || 0) : null;
}

const parseCount = (text, max) =>
  /^\s*\d+\s*$/.test(String(text)) ? clamp(Number(text), max) : null;

const NEEDS_PLAYERS = ['run', 'wide', 'noball', 'bye', 'legbye', 'wicket'];

// Returns { state } when something changed, { error, need? } when refused,
// or {} when there is nothing to do.
export function apply(prev, action) {
  if (NEEDS_PLAYERS.includes(action.type)) {
    const m = missing(prev);
    if (m.length) {
      return { error: `Select ${m.map((x) => x.label).join(', ')} first`, need: m.map((x) => x.field) };
    }
    if (prev.slots[prev.cur].w >= 10) return { error: 'All out. Change the live innings' };
  }

  const S = structuredClone(prev);
  const score = S.slots[S.cur];
  const striker = S.bat[S.s];

  switch (action.type) {
    case 'run': {
      const n = action.runs;
      score.r += n;
      striker.r += n;
      striker.b += 1;
      S.bw.r += n;
      legalBall(S);
      changeEnds(S, n);
      break;
    }
    case 'wide':
    case 'noball':
      score.r += 1;
      S.extras += 1;
      S.bw.r += 1;
      break;
    case 'bye':
    case 'legbye':
      score.r += 1;
      S.extras += 1;
      striker.b += 1;
      legalBall(S);
      changeEnds(S, 1);
      break;
    case 'wicket':
      score.w += 1;
      S.bw.w += 1;
      S.out[S.cur].push(striker.n);
      // Replace the dismissed batsman before ends change, so the
      // right slot is emptied when the wicket ends the over.
      S.bat[S.s] = batter();
      legalBall(S);
      changeEnds(S, 0);
      break;
    case 'swap':
      swap(S);
      break;
    case 'innings':
      if (!INNINGS.includes(action.value) || action.value === S.cur) return {};
      Object.assign(S, { cur: action.value, balls: 0, extras: 0, s: 0, bat: [batter(), batter()], bw: bowler(), bws: {}, lastOver: '' });
      break;
    case 'batter': {
      const { index, name } = action;
      if (!name || name === S.bat[index].n || name === S.bat[1 - index].n) return {};
      S.bat[index] = batter(name);
      break;
    }
    case 'bowler': {
      const { name } = action;
      if (!name || name === S.bw.n || name === S.lastOver) return {};
      if (S.bw.n) S.bws[S.bw.n] = { balls: S.bw.balls, r: S.bw.r, w: S.bw.w };
      S.bw = { ...bowler(name), ...S.bws[name] };
      break;
    }
    case 'edit': {
      const v = action.values;
      const next = {
        r: parseCount(v.total, 9999),
        w: parseCount(v.wickets, 10),
        extras: parseCount(v.extras, 999),
        balls: parseOvers(v.overs),
        day: parseOvers(v.day),
      };
      if (Object.values(next).includes(null)) {
        return { error: 'Use whole numbers, and overs like 3 or 3.2' };
      }
      // Correcting the over count reopens the choice of bowler.
      if (next.balls !== S.balls) S.lastOver = '';
      Object.assign(score, { r: next.r, w: next.w });
      Object.assign(S, { extras: next.extras, balls: next.balls, day: next.day });
      break;
    }
    default:
      return {};
  }
  return { state: S };
}

export const initHistory = (now = fresh()) => ({ now, past: [], future: [], notice: null });

let noticeId = 0;
const notice = (text, extra) => ({ id: (noticeId += 1), text, ...extra });

// Undo and redo never revert team names or squads.
const keepTeams = (snapshot, from) => ({ ...snapshot, teams: from.teams, squads: from.squads });

export function reducer(h, action) {
  switch (action.type) {
    case 'undo':
      if (!h.past.length) return h;
      return {
        now: keepTeams(h.past.at(-1), h.now),
        past: h.past.slice(0, -1),
        future: [...h.future, h.now],
        notice: null,
      };
    case 'redo':
      if (!h.future.length) return h;
      return {
        now: keepTeams(h.future.at(-1), h.now),
        past: [...h.past, h.now],
        future: h.future.slice(0, -1),
        notice: null,
      };
    case 'reset':
      return initHistory({ ...fresh(), teams: h.now.teams, squads: h.now.squads });
    case 'teams': {
      const clean = (list) => [...new Set(list.map((s) => s.trim()).filter(Boolean))];
      const name = (k) => action.teams[k].trim() || h.now.teams[k];
      return {
        ...h,
        now: {
          ...h.now,
          teams: { A: name('A'), B: name('B') },
          squads: { A: clean(action.squads.A), B: clean(action.squads.B) },
        },
        notice: notice('Teams sent to the board', { tone: 'ok' }),
      };
    }
    case 'bringBack':
      return {
        ...h,
        now: {
          ...h.now,
          out: { ...h.now.out, [h.now.cur]: h.now.out[h.now.cur].filter((n) => n !== action.name) },
        },
      };
    default: {
      const res = apply(h.now, action);
      if (res.error) return { ...h, notice: notice(res.error, { need: res.need }) };
      if (!res.state) return h;
      const overDone = res.state.balls !== h.now.balls && res.state.balls % 6 === 0 && action.type !== 'edit' && action.type !== 'innings';
      return {
        now: res.state,
        past: [...h.past, h.now].slice(-UNDO_LIMIT),
        future: [],
        notice: overDone ? notice('Over complete. Change the bowler', { tone: 'ok' }) : null,
      };
    }
  }
}
