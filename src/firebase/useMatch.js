// The match on a scorer's screen. With Firebase it is shared by every
// signed-in device; without, it lives in this browser only.
import { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import { doc, onSnapshot, runTransaction, setDoc } from 'firebase/firestore';
import { db } from './config.js';
import { fresh, initHistory, reducer } from '../cricket/engine.js';
import { changed, commit, packHistory, preview, settle } from '../cricket/shared.js';
import { createKeys, isMatchId } from '../live/sign.js';

const WAIT_MS = 6000;
const RETRY_MS = 3000;
const STATE_KEY = 'jc-sb-match';
const KEYS_KEY = 'jc-sb-keys';
const QUEUE_KEY = 'jc-sb-queue';
const STALE = 'The other scorer changed the match. Check the score, then tap again';

// Only signed-in scorers can read it: it holds the key that signs the score.
const matchRef = () => doc(db, 'matches', 'current', 'private', 'scorer');

const read = (key) => {
  try { return JSON.parse(localStorage.getItem(key)); } catch { return null; }
};
const write = (key, value) => {
  try { localStorage.setItem(key, JSON.stringify(value)); } catch { /* storage blocked */ }
};

function load() {
  let keys = read(KEYS_KEY);
  if (!(keys && isMatchId(keys.id) && keys.secret)) keys = createKeys();
  write(KEYS_KEY, keys);
  const saved = read(STATE_KEY);
  const history = saved?.now?.slots ? { ...saved, notice: null } : initHistory(fresh());
  history.rev ||= db ? 0 : Date.now();
  return { base: { keys, history }, queue: (db && read(QUEUE_KEY)) || [] };
}

let noticeId = 0;

export function useMatch() {
  const [{ base, queue }, setState] = useState(load);
  const [notice, setNotice] = useState(null);
  const [sync, setSync] = useState(db ? 'loading' : 'off');
  const [stuck, setStuck] = useState(false);
  const [retry, setRetry] = useState(0);
  const sending = useRef(false);
  const latest = useRef();
  latest.current = { base, queue };

  const { keys } = base;
  const view = useMemo(() => preview(base.history, queue), [base.history, queue]);
  const history = useMemo(() => ({ ...view, notice }), [view, notice]);
  const shown = useRef();
  shown.current = history;

  const say = useCallback((text) => setNotice({ id: `s${(noticeId += 1)}`, text }), []);

  useEffect(() => {
    write(KEYS_KEY, base.keys);
    const { now, past, future, rev } = base.history;
    write(STATE_KEY, { now, past, future, rev });
  }, [base]);
  useEffect(() => write(QUEUE_KEY, queue), [queue]);

  const dispatch = useCallback((input) => {
    const action = { ...input, at: Date.now() };
    const before = shown.current;
    const after = reducer(before, action);
    setNotice(after.notice);
    shown.current = after; // a second tap before the next render builds on this one
    if (!changed(before, after)) return;
    if (!db) {
      setState((s) => {
        const next = reducer(s.base.history, action);
        return { ...s, base: { ...s.base, history: { ...next, rev: Math.max(s.base.history.rev + 1, action.at) } } };
      });
      return;
    }
    const item = { key: `${action.at}-${Math.random().toString(36).slice(2, 8)}`, action };
    setState((s) => ({ ...s, queue: [...s.queue, { ...item, seen: s.base.history.rev }] }));
  }, []);

  // Follow the stored match.
  useEffect(() => {
    if (!db) return undefined;
    const timer = setTimeout(() => setSync((v) => (v === 'loading' ? 'local' : v)), WAIT_MS);
    const stop = onSnapshot(matchRef(), { includeMetadataChanges: true }, (snap) => {
      if (snap.metadata.fromCache || snap.metadata.hasPendingWrites) return;
      const d = snap.data();
      if (d) {
        setState((s) => settle(s, d, d.last));
        setSync('synced');
        return;
      }
      // Nothing stored yet: this device's match becomes the shared one.
      const { keys: k, history: h } = latest.current.base;
      runTransaction(db, async (tx) => {
        if ((await tx.get(matchRef())).exists()) return;
        tx.set(matchRef(), { id: k.id, secret: k.secret, rev: h.rev || Date.now(), data: packHistory(h) });
      }).catch(() => setSync('local'));
    }, (error) => {
      console.warn('Shared match', error.code);
      setSync('local');
    });
    return () => { clearTimeout(timer); stop(); };
  }, []);

  // Save queued taps one at a time, oldest first.
  useEffect(() => {
    const item = queue[0];
    if (!db || sync === 'loading' || !item || sending.current) return;
    sending.current = true;
    runTransaction(db, async (tx) => {
      const snap = await tx.get(matchRef());
      if (!snap.exists()) throw new Error('no match stored');
      const result = commit(snap.data(), item);
      if (result.doc && result.doc !== snap.data()) tx.set(matchRef(), result.doc);
      return result;
    }).then((result) => {
      sending.current = false;
      setStuck(false);
      if (result.stale) say(STALE);
      setState((s) => {
        if (result.doc) return settle(s, result.doc, item.key);
        const rest = s.queue.filter((q) => q.key !== item.key && !(result.stale && q.seen === item.seen));
        return { ...s, queue: rest };
      });
    }).catch((error) => {
      console.warn('Shared match', error.code ?? error.message);
      setStuck(true);
      setTimeout(() => { sending.current = false; setRetry((n) => n + 1); }, RETRY_MS);
    });
  }, [queue, sync, retry, say]);

  // Tell the public page and the LED transmitter which match is on. Anyone may
  // read this; only scorers may write it.
  useEffect(() => {
    if (!db || sync !== 'synced') return;
    setDoc(doc(db, 'liveScores', 'current'), { id: keys.id }).catch((e) => console.warn('Public match', e.code));
  }, [sync, keys.id]);

  return {
    keys,
    history,
    dispatch,
    confirmed: base.history,
    sync: stuck ? 'local' : sync,
  };
}
