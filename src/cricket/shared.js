// Two or more scorers, one match. The stored copy is the truth. Every tap is
// queued and replayed on top of it, so no one's entry silently disappears.
import { reducer } from './engine.js';

// Tapped while the other scorer was changing the match, these could count a
// ball twice or undo the wrong thing, so they are refused instead.
const GUARDED = new Set(['run', 'wide', 'noball', 'bye', 'legbye', 'wicket', 'swap', 'innings', 'edit', 'undo', 'redo', 'reset']);

export const packHistory = ({ now, past, future }) => JSON.stringify({ now, past, future });
export const unpackHistory = (doc) => ({ ...JSON.parse(doc.data), notice: null, rev: doc.rev });

export const changed = (a, b) => a.now !== b.now || a.past !== b.past || a.future !== b.future;

// What this device shows: the stored match plus its own unsent taps.
export const preview = (history, queue) => queue.reduce((h, item) => reducer(h, item.action), history);

// Lands one queued tap on the stored match.
export function commit(stored, item) {
  if (stored.last === item.key) return { doc: stored }; // already saved
  if (GUARDED.has(item.action.type) && stored.rev !== item.seen) return { stale: true };
  const before = unpackHistory(stored);
  const after = reducer(before, item.action);
  if (!changed(before, after)) return { skip: true };
  const rev = Math.max(stored.rev + 1, item.action.at);
  return { doc: { id: stored.id, secret: stored.secret, rev, data: packHistory(after), last: item.key } };
}

export const fromDoc = (doc) => ({ keys: { id: doc.id, secret: doc.secret }, history: unpackHistory(doc) });

// Takes a saved copy into this device's state. `saved` is our own tap, if any.
export function settle({ base, queue }, doc, saved) {
  const item = queue.find((q) => q.key === saved);
  const rest = queue.filter((q) => q !== item);
  return {
    base: doc.rev >= (base.history.rev || 0) || doc.id !== base.keys.id ? fromDoc(doc) : base,
    // Later taps were made on top of this one, so they now expect its number.
    queue: item ? rest.map((q) => (q.seen === item.seen ? { ...q, seen: doc.rev } : q)) : rest,
  };
}
