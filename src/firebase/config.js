// The one place Firebase is initialised. Import auth and db from here.
import { initializeApp } from 'firebase/app';
import { getAuth } from 'firebase/auth';
import { getFirestore } from 'firebase/firestore';
import { firebaseOptions } from './options.js';

const { options, missing } = firebaseOptions(import.meta.env);

// Without settings the scoreboard keeps working as before.
export const isFirebaseConfigured = missing.length === 0;

const app = isFirebaseConfigured ? initializeApp(options) : null;
export const auth = app && getAuth(app);
export const db = app && getFirestore(app);
