import { useEffect, useMemo, useState } from 'react';
import { ExternalLink, LogOut, Share2 } from 'lucide-react';
import Board, { boardView } from './components/Board.jsx';
import Controls from './components/Controls.jsx';
import ShareDialog from './components/ShareDialog.jsx';
import TopBar from './components/TopBar.jsx';
import { overs } from './cricket/engine.js';
import { useMatch } from './firebase/useMatch.js';
import { usePublisher } from './live/useLive.js';
import { liveLink } from './live/match.js';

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
  const { keys, history, dispatch, confirmed, sync } = useMatch();
  const [sharing, setSharing] = useState(false);

  // Memoised so that a notice or tab change does not publish again.
  const view = useMemo(() => boardView(history.now), [history.now]);
  // Only the saved match goes to viewers and panels, so two scorers agree.
  const sent = useMemo(() => boardView(confirmed.now), [confirmed.now]);
  const status = usePublisher(keys, sync === 'loading' ? null : sent, confirmed.rev);

  if (sync === 'loading') {
    return <main className="gate"><p role="status">Loading the match</p></main>;
  }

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
