import { isMatchId } from './sign.js';

// Set VITE_MATCH_ID to give the public a short address: live.html with no code.
const fixed = import.meta.env.VITE_MATCH_ID;

export function matchFromAddress() {
  const id = new URLSearchParams(location.hash.slice(1)).get('watch') || fixed;
  return isMatchId(id) ? id : null;
}

export function liveLink(id) {
  const url = new URL('live.html', location.href);
  url.hash = id === fixed ? '' : `watch=${id}`;
  return url.href.replace(/#$/, '');
}
