// One match can be open on several devices. Every change gets a higher
// revision number, and the highest one wins.
import { reducer } from './engine.js';

export function sharedReducer(h, action) {
  if (action.type === 'load') return { ...action.history, notice: null };
  if (action.type === 'stamp') return { ...h, rev: action.at };
  const next = reducer(h, action);
  const changed = next.now !== h.now || next.past !== h.past || next.future !== h.future;
  return changed ? { ...next, rev: Math.max((h.rev || 0) + 1, action.at) } : next;
}

export const packHistory = ({ now, past, future }) => JSON.stringify({ now, past, future });
export const unpackHistory = (doc) => ({ ...JSON.parse(doc.data), rev: doc.rev });

// What to do with the stored match: take it, or keep ours (and upload it).
// The match code always comes from the store, so one device with old data
// can never replace the code the transmitter and viewers are following.
export const takeStored = (doc, keys, rev) => !!doc && (doc.id !== keys.id || doc.rev > (rev || 0));
