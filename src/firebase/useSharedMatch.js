import { useEffect, useRef, useState } from 'react';
import { doc, onSnapshot, setDoc } from 'firebase/firestore';
import { db } from './config.js';
import { packHistory, takeStored, unpackHistory } from '../cricket/shared.js';

const WAIT_MS = 6000;

// Only signed-in scorers can read it: it holds the key that signs the score.
const matchRef = () => doc(db, 'matches', 'current', 'private', 'scorer');

// Keeps the match and its code the same on every signed-in device.
// 'loading' until the server answers, then 'synced'; 'local' when it cannot
// be reached; 'off' without Firebase.
export function useSharedMatch(keys, history, onStored) {
  const [sync, setSync] = useState(db ? 'loading' : 'off');
  const mine = useRef({});
  mine.current = { keys, rev: history.rev };
  const stored = useRef(0);
  const apply = useRef(onStored);
  apply.current = onStored;

  useEffect(() => {
    if (!db) return undefined;
    const timer = setTimeout(() => setSync((s) => (s === 'loading' ? 'local' : s)), WAIT_MS);
    const stop = onSnapshot(matchRef(), { includeMetadataChanges: true }, (snap) => {
      if (snap.metadata.fromCache) return; // wait for the server's answer
      const d = snap.data();
      stored.current = d?.rev ?? 0;
      if (takeStored(d, mine.current.keys, mine.current.rev)) {
        apply.current({ id: d.id, secret: d.secret }, unpackHistory(d));
      }
      setSync('synced');
    }, (error) => {
      console.warn('Shared match', error.code);
      setSync('local');
    });
    return () => { clearTimeout(timer); stop(); };
  }, []);

  useEffect(() => {
    if (sync !== 'synced' || !history.rev || history.rev <= stored.current) return;
    stored.current = history.rev;
    setDoc(matchRef(), { id: keys.id, secret: keys.secret, rev: history.rev, data: packHistory(history) })
      .catch((error) => {
        console.warn('Shared match', error.code);
        setSync('local');
      });
  }, [sync, keys, history]);

  return sync;
}
