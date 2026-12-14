import { test } from 'node:test';
import assert from 'node:assert/strict';
import { apply, fresh, initHistory, parseOvers, reducer } from '../src/cricket/engine.js';
import { createKeys, isMatchId, seal, sealLines, unseal } from '../src/live/sign.js';
import { hardwareBody, hardwareFields } from '../src/live/hardware.js';
import nacl from 'tweetnacl';
import { packHistory, sharedReducer, takeStored, unpackHistory } from '../src/cricket/shared.js';

const ready = () => {
  const S = fresh();
  S.squads = { A: ['Arun', 'Bala', 'Chandran'], B: ['Kumar', 'Siva'] };
  S.bat = [{ n: 'Arun', r: 0, b: 0 }, { n: 'Bala', r: 0, b: 0 }];
  S.bw = { n: 'Kumar', balls: 0, r: 0, w: 0 };
  return S;
};
const play = (S, ...actions) =>
  actions.reduce((s, a) => apply(s, typeof a === 'number' ? { type: 'run', runs: a } : { type: a }).state, S);

test('4 then 1 scores 5, takes 2 balls and swaps strike', () => {
  const S = play(ready(), 4, 1);
  assert.deepEqual(S.slots.A1, { r: 5, w: 0 });
  assert.equal(S.bat[0].r, 5);
  assert.equal(S.bw.r, 5);
  assert.equal(S.balls, 2);
  assert.equal(S.s, 1);
});

test('strike changes at the end of an over', () => {
  const S = play(ready(), 0, 0, 0, 0, 0, 0);
  assert.equal(S.balls, 6);
  assert.equal(S.day, 6);
  assert.equal(S.s, 1);
});

test('a single off the last ball keeps the same batsman on strike', () => {
  assert.equal(play(ready(), 0, 0, 0, 0, 0, 1).s, 0);
  assert.equal(play(ready(), 0, 0, 0, 0, 0, 'bye').s, 0);
});

test('wide adds a run and an extra but no ball', () => {
  const S = play(ready(), 'wide');
  assert.equal(S.slots.A1.r, 1);
  assert.equal(S.extras, 1);
  assert.equal(S.balls, 0);
});

test('wicket empties the striker and lists them as out', () => {
  const S = play(ready(), 'wicket');
  assert.equal(S.bat[0].n, '');
  assert.equal(S.bat[1].n, 'Bala');
  assert.deepEqual(S.out.A1, ['Arun']);
  assert.deepEqual(S.squads.A, ['Arun', 'Bala', 'Chandran']);
  assert.equal(S.bw.w, 1);
});

test('wicket on the last ball removes the right batsman', () => {
  const S = play(ready(), 0, 0, 0, 0, 0, 'wicket');
  assert.equal(S.bat[0].n, '');
  assert.equal(S.bat[1].n, 'Bala');
  assert.equal(S.s, 1);
});

test('scoring is refused until the players are chosen', () => {
  const res = apply(fresh(), { type: 'run', runs: 1 });
  assert.equal(res.error, 'Select Batsman 1, Batsman 2, Bowler first');
  assert.deepEqual(res.need, ['bat0', 'bat1', 'bowler']);
});

test('nothing is added after ten wickets', () => {
  const S = ready();
  S.slots.A1.w = 10;
  assert.match(apply(S, { type: 'run', runs: 4 }).error, /All out/);
});

test('manual edit keeps part overs and refuses bad input', () => {
  const values = { total: '40', wickets: '12', extras: '3', overs: '3.2', day: '10' };
  const S = apply(ready(), { type: 'edit', values }).state;
  assert.equal(S.balls, 20);
  assert.equal(S.day, 60);
  assert.equal(S.slots.A1.w, 10);
  assert.ok(apply(ready(), { type: 'edit', values: { ...values, overs: '3.7' } }).error);
  assert.equal(parseOvers('x'), null);
});

test('a returning bowler gets their figures back', () => {
  let S = play(ready(), 4);
  S = apply(S, { type: 'bowler', name: 'Siva' }).state;
  S = apply(S, { type: 'bowler', name: 'Kumar' }).state;
  assert.deepEqual(S.bw, { n: 'Kumar', balls: 1, r: 4, w: 0 });
});

test('undo and redo are limited to three steps and keep team names', () => {
  let h = initHistory(ready());
  for (let i = 0; i < 5; i += 1) h = reducer(h, { type: 'run', runs: 1 });
  h = reducer(h, { type: 'teams', teams: { A: 'JC', B: 'Visitors' }, squads: h.now.squads });
  for (let i = 0; i < 5; i += 1) h = reducer(h, { type: 'undo' });
  assert.equal(h.now.slots.A1.r, 2);
  assert.equal(h.now.teams.A, 'JC');
  for (let i = 0; i < 5; i += 1) h = reducer(h, { type: 'redo' });
  assert.equal(h.now.slots.A1.r, 5);
});

test('viewers accept only messages signed by the scorer', () => {
  const scorer = createKeys();
  const other = createKeys();
  assert.ok(isMatchId(scorer.id));
  const message = seal(scorer.secret, { seq: 1, view: { total: 'தமிழ்' } });
  assert.equal(unseal(scorer.id, message).view.total, 'தமிழ்');
  assert.equal(unseal(scorer.id, seal(other.secret, { seq: 2 })), null);
  assert.equal(unseal(scorer.id, message.replace('seq', 'sqe')), null);
  assert.equal(unseal(scorer.id, 'junk'), null);
});

test('after an over nothing can be scored until the bowler changes', () => {
  const S = play(ready(), 0, 0, 0, 0, 0, 0);
  for (const type of ['run', 'wide', 'noball', 'bye', 'legbye', 'wicket']) {
    assert.equal(apply(S, { type, runs: 1 }).error, 'Select a new bowler first');
  }
  assert.deepEqual(apply(S, { type: 'bowler', name: 'Kumar' }), {});
  const next = apply(S, { type: 'bowler', name: 'Siva' }).state;
  assert.equal(apply(next, { type: 'run', runs: 1 }).state.balls, 7);
});

test('the last bowler cannot return until another over is bowled', () => {
  let S = apply(play(ready(), 0, 0, 0, 0, 0, 0), { type: 'bowler', name: 'Siva' }).state;
  assert.deepEqual(apply(S, { type: 'bowler', name: 'Kumar' }), {});
  S = play(S, 0, 0, 0, 0, 0, 0);
  assert.equal(apply(S, { type: 'bowler', name: 'Kumar' }).state.bw.balls, 6);
});

test('undoing the last ball of an over frees the same bowler', () => {
  let h = initHistory(ready());
  for (let i = 0; i < 6; i += 1) h = reducer(h, { type: 'run', runs: 0 });
  h = reducer(reducer(h, { type: 'undo' }), { type: 'run', runs: 2 });
  assert.equal(h.now.slots.A1.r, 2);
});

test('the LED cabinets get 19 values in a fixed order', () => {
  const S = play(ready(), 4, 1);
  S.teams.B = 'யாழ்';
  const f = hardwareFields(S);
  assert.equal(f.length, 19);
  assert.deepEqual(f.slice(0, 7), ['5', '0', '0', 'Arun', '5(2)', '>Bala', '0(0)']);
  assert.deepEqual(f.slice(7, 13), ['0.2', '0.2', 'Kumar', '0.2', '5', '0']);
  assert.deepEqual(f.slice(13), ['Jaffna College', '????', '5/0', '-', '-', '-']);
});

test('the cabinet message is signed and one value per line', () => {
  const keys = createKeys();
  const S = ready();
  S.bat[0].n = 'A\nB';
  const message = sealLines(keys.secret, hardwareBody(7, S));
  const cut = message.indexOf('\n');
  const body = message.slice(cut + 1);
  assert.equal(body.split('\n').length, 20);
  const bytes = (b) => new Uint8Array(Buffer.from(b, 'base64url'));
  assert.ok(nacl.sign.detached.verify(new TextEncoder().encode(body), bytes(message.slice(0, cut)), bytes(keys.id)));
});

test('a shared match: changes get a higher revision, a notice does not', () => {
  let h = { ...initHistory(ready()), rev: 100 };
  h = sharedReducer(h, { type: 'run', runs: 4, at: 500 });
  assert.equal(h.rev, 500);
  h = sharedReducer(h, { type: 'undo', at: 400 }); // a slower clock still moves forward
  assert.equal(h.rev, 501);
  h = sharedReducer(h, { type: 'undo', at: 900 }); // nothing left to undo
  assert.equal(h.rev, 501);
});

test('a shared match: another device gets the same board and code', () => {
  const h = sharedReducer({ ...initHistory(ready()), rev: 1 }, { type: 'run', runs: 6, at: 50 });
  const doc = { id: 'phone', rev: h.rev, data: packHistory(h) };
  assert.ok(takeStored(doc, { id: 'laptop' }, 9999)); // the stored code wins
  assert.ok(takeStored(doc, { id: 'phone' }, 1));
  assert.ok(!takeStored(doc, { id: 'phone' }, 60)); // our newer offline edits stay
  assert.ok(!takeStored(undefined, { id: 'phone' }, 0));
  const copy = sharedReducer(initHistory(), { type: 'load', history: unpackHistory(doc) });
  assert.deepEqual(copy.now, h.now);
  assert.equal(packHistory(copy), doc.data);
});
