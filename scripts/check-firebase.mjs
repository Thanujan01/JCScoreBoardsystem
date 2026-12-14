// npm run check:firebase : reports which setup steps are done.
import { existsSync } from 'node:fs';
import { initializeApp } from 'firebase/app';
import { getAuth, signInWithEmailAndPassword } from 'firebase/auth';
import { doc, getDocFromServer, getFirestore, setDoc, setLogLevel } from 'firebase/firestore';
import { firebaseOptions } from '../src/firebase/options.js';

const finish = (ok, text) => {
  console.log(`${ok ? 'OK  ' : 'FIX '} ${text}`);
  if (!ok) process.exitCode = 1;
};

if (!existsSync('.env')) {
  finish(false, 'No .env file. Copy .env.example to .env and fill it in.');
  process.exit();
}
process.loadEnvFile('.env');
const { options, missing } = firebaseOptions(process.env);
if (missing.length) {
  finish(false, `Empty in .env: ${missing.join(', ')}`);
  process.exit();
}
finish(true, `Settings found for project "${options.projectId}"`);

const app = initializeApp(options);
setLogLevel('silent');
const within = (ms, promise) =>
  Promise.race([promise, new Promise((_, no) => setTimeout(() => no({ code: 'timeout' }), ms))]);

// A sign in that must fail: the error says whether email login is switched on.
try {
  await within(15000, signInWithEmailAndPassword(getAuth(app), 'setup-check@example.com', 'not-a-real-password'));
  finish(false, 'The test account signed in. Delete setup-check@example.com under Authentication.');
} catch (e) {
  if (['auth/invalid-credential', 'auth/user-not-found', 'auth/wrong-password'].includes(e.code)) {
    finish(true, 'Email/Password sign in is enabled');
  } else if (['auth/operation-not-allowed', 'auth/configuration-not-found'].includes(e.code)) {
    finish(false, 'Enable Authentication > Sign-in method > Email/Password');
  } else {
    finish(false, `Authentication: ${e.code} (check the API key and your internet)`);
  }
}

// With no one signed in, the published rules must allow public reading of
// scores and refuse everything else.
const db = getFirestore(app);
const attempt = async (promise) => {
  try {
    await within(15000, promise);
    return 'allowed';
  } catch (e) {
    return e.code;
  }
};

const read = await attempt(getDocFromServer(doc(db, 'liveScores', 'setup-check')));
if (read === 'allowed') {
  const write = await attempt(setDoc(doc(db, 'liveScores', 'setup-check'), { test: true }));
  const secret = await attempt(getDocFromServer(doc(db, 'matches', 'setup-check', 'private', 'state')));
  const locked = write === 'permission-denied' && secret === 'permission-denied';
  finish(locked, locked
    ? 'Security rules are published: public can read scores, cannot write'
    : 'The public can write or read private data. Publish firestore.rules now.');
} else if (read === 'permission-denied') {
  finish(false, 'Publish firestore.rules under Firestore Database > Rules');
} else {
  finish(false, `Firestore: ${read}. Create the database under Build > Firestore Database.`);
}
process.exit();
