// Who is signed in, and may they score? The security rules decide; this only
// controls which screen is shown.
import { useCallback, useEffect, useState } from 'react';
import { onAuthStateChanged, signInWithEmailAndPassword, signOut } from 'firebase/auth';
import { doc, getDocFromServer } from 'firebase/firestore';
import { auth, db } from './config.js';

// Remembered so a signed in scorer can still open the page without signal.
const CACHE = 'jc-sb-admin';
const remembered = () => {
  try { return localStorage.getItem(CACHE); } catch { return null; }
};
const remember = (uid) => {
  try { uid ? localStorage.setItem(CACHE, uid) : localStorage.removeItem(CACHE); } catch { /* storage blocked */ }
};

// A document only admins may read, whether or not it exists.
const checkAdmin = () => getDocFromServer(doc(db, 'matches', 'admin-check', 'private', 'state'));

export function useAdmin() {
  const [state, setState] = useState('loading');
  const [attempt, setAttempt] = useState(0);

  useEffect(() => {
    let current = 0;
    return onAuthStateChanged(auth, async (user) => {
      const run = (current += 1);
      if (!user) {
        setState('signedOut');
        return;
      }
      setState(remembered() === user.uid ? 'admin' : 'loading');
      try {
        await checkAdmin();
        if (run !== current) return;
        remember(user.uid);
        setState('admin');
      } catch (e) {
        if (run !== current) return;
        if (e.code === 'permission-denied') {
          remember(null);
          setState('notAdmin');
        } else if (remembered() !== user.uid) {
          setState('error');
        }
      }
    });
  }, [attempt]);

  return {
    state,
    retry: useCallback(() => setAttempt((n) => n + 1), []),
    signIn: useCallback((email, password) => signInWithEmailAndPassword(auth, email, password), []),
    signOut: useCallback(() => {
      remember(null);
      return signOut(auth);
    }, []),
  };
}
