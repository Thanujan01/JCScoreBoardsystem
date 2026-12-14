import { isMatchId } from './sign.js';

const env = import.meta.env;
const project = env.VITE_FIREBASE_PROJECT_ID;

// The scorer records the match code here; anyone may read it. The LED
// transmitter reads the same address (Esp32/TX_dashboard/cloud.h).
const CURRENT = `https://firestore.googleapis.com/v1/projects/${project}/databases/(default)/documents/liveScores/current`;

// An old style link, with the code after "#watch=".
export function matchFromAddress() {
  const id = new URLSearchParams(location.hash.slice(1)).get('watch');
  return isMatchId(id) ? id : null;
}

export async function currentMatch() {
  if (!project) return null;
  const response = await fetch(CURRENT, { cache: 'no-store' });
  const id = (await response.json()).fields?.id?.stringValue;
  return isMatchId(id) ? id : null;
}

// The public address never changes. VITE_PUBLIC_URL sets it to your own domain.
export function liveLink(id) {
  const url = new URL(env.VITE_PUBLIC_URL || './', location.href);
  url.hash = project ? '' : `watch=${id}`;
  return url.href.replace(/#$/, '');
}
