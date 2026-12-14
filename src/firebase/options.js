// Reads the web app settings from environment variables.
// Shared by the website and scripts/check-firebase.mjs.
const KEYS = {
  apiKey: 'VITE_FIREBASE_API_KEY',
  authDomain: 'VITE_FIREBASE_AUTH_DOMAIN',
  projectId: 'VITE_FIREBASE_PROJECT_ID',
  storageBucket: 'VITE_FIREBASE_STORAGE_BUCKET',
  messagingSenderId: 'VITE_FIREBASE_MESSAGING_SENDER_ID',
  appId: 'VITE_FIREBASE_APP_ID',
};

export function firebaseOptions(env) {
  const options = Object.fromEntries(Object.entries(KEYS).map(([key, name]) => [key, env[name]?.trim() || '']));
  const missing = Object.entries(KEYS).filter(([key]) => !options[key]).map(([, name]) => name);
  return { options, missing };
}
