import { useCallback, useEffect, useMemo, useReducer, useState } from 'react';
import { ExternalLink, LogOut, Share2 } from 'lucide-react';
import Board, { boardView } from './components/Board.jsx';
import Controls from './components/Controls.jsx';
import ShareDialog from './components/ShareDialog.jsx';
import TopBar from './components/TopBar.jsx';
import { fresh, initHistory, overs } from './cricket/engine.js';
import { sharedReducer } from './cricket/shared.js';
import { isFirebaseConfigured } from './firebase/config.js';
import { useSharedMatch } from './firebase/useSharedMatch.js';
import { createKeys, isMatchId } from './live/sign.js';
import { usePublisher } from './live/useLive.js';
import { liveLink } from './live/match.js';

const STATE_KEY = 'jc-sb-match';
const KEYS_KEY = 'jc-sb-keys';

const read = (key) => {
  try { return JSON.parse(localStorage.getItem(key)); } catch { return null; }
};
const write = (key, value) => {
  try { localStorage.setItem(key, JSON.stringify(value)); } catch { /* storage blocked */ }
};

function loadKeys() {
  const saved = read(KEYS_KEY);
  if (saved && isMatchId(saved.id) && saved.secret) return saved;
  const keys = createKeys();
  write(KEYS_KEY, keys);
  return keys;
}

function loadHistory() {
  const saved = read(STATE_KEY);
  const history = saved?.now?.slots ? { ...saved, notice: null } : initHistory(fresh());
  // Never changed here yet: with a shared match, take the stored one.
  return { ...history, rev: history.rev || (isFirebaseConfigured ? 0 : Date.now()) };
}

function Toast({ notice }) {
  const [shown, setShown] = useState(null);
  useEffect(() => {
    if (!notice) return undefined;
    setShown(notice);
    const t = setTimeout(() => setShown(null), 2800);
    return () => clearTimeout(t);
  }, [notice]);
  return (
    <div className="toast-area" role="alert">
      {shown && <div key={shown.id} className={`toast ${shown.tone ?? 'bad'}`}>{shown.text}</div>}
    </div>
  );
}

// Phone layout: the score stays on screen while the scorer taps.
function Strip({ view }) {
  const score = view.slots[view.cur];
  return (
    <div className="strip">
      <div className="strip-score">
        <b>{score.r}/{score.w}</b>
        <span>{overs(view.balls)} overs</span>
        <span className="team">{view.teams[view.cur[0]]}</span>
      </div>
      <div className="strip-players">
        {view.bat.map((b, i) => (
          <span key={i} className={view.s === i ? 'on' : ''}>
            <span className="who">{b.n || `Batsman ${i + 1}`}</span> {b.r}({b.b})
          </span>
        ))}
        <span><span className="who">{view.bw.n || 'Bowler'}</span> {view.bw.w}/{view.bw.r}</span>
      </div>
    </div>
  );
}

export default function Scorer({ onSignOut }) {
  const [keys, setKeys] = useState(loadKeys);
  const [history, change] = useReducer(sharedReducer, undefined, loadHistory);
  const dispatch = useCallback((action) => change({ ...action, at: Date.now() }), []);
  const [sharing, setSharing] = useState(false);

  // Memoised so that a notice or tab change does not publish again.
  const view = useMemo(() => boardView(history.now), [history.now]);
  const sync = useSharedMatch(keys, history, (sharedKeys, sharedHistory) => {
    if (sharedKeys.id !== keys.id) {
      write(KEYS_KEY, sharedKeys);
      setKeys(sharedKeys);
    }
    change({ type: 'load', history: sharedHistory });
  });
  const status = usePublisher(keys, sync === 'loading' ? null : view, history.rev);

  // Nothing stored anywhere yet: this device's match becomes the shared one.
  useEffect(() => {
    if (sync !== 'loading' && !history.rev) dispatch({ type: 'stamp' });
  }, [sync, history.rev, dispatch]);

  useEffect(() => {
    write(STATE_KEY, { now: history.now, past: history.past, future: history.future, rev: history.rev });
  }, [history.now, history.past, history.future, history.rev]);

  const link = liveLink(keys.id);

  if (sync === 'loading') {
    return <main className="gate"><p role="status">Loading the match</p></main>;
  }

  return (
    <>
      <TopBar
        state={sync === 'local' ? 'offline' : status}
        label={sync === 'local' ? 'Not synced' : { online: 'Live', connecting: 'Connecting', offline: 'Offline' }[status]}
      >
        <a className="btn small" href={link} target="_blank" rel="noreferrer" aria-label="Open live page"><ExternalLink /><span>Live page</span></a>
        <button type="button" className="btn small" aria-label="Share" onClick={() => setSharing(true)}><Share2 /><span>Share</span></button>
        {onSignOut && (
          <button type="button" className="btn small" aria-label="Sign out" title="Sign out" onClick={onSignOut}><LogOut /><span>Sign out</span></button>
        )}
      </TopBar>
      <main className="scorer">
        <div className="board-col"><Board view={view} /></div>
        {/* Sticks to the top once the board has scrolled away */}
        <Strip view={view} />
        <Controls history={history} dispatch={dispatch} />
      </main>
      <Toast notice={history.notice} />
      {sharing && <ShareDialog link={link} onClose={() => setSharing(false)} />}
    </>
  );
}
