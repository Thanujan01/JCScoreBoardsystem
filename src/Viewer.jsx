import { useEffect, useState } from 'react';
import { Maximize, Share2 } from 'lucide-react';
import Board from './components/Board.jsx';
import ShareDialog from './components/ShareDialog.jsx';
import TopBar from './components/TopBar.jsx';
import { liveLink } from './live/match.js';
import { useSubscriber } from './live/useLive.js';

// Stops a display screen from sleeping (only works on https or localhost).
function useWakeLock() {
  useEffect(() => {
    let lock;
    const request = async () => {
      if (document.visibilityState !== 'visible') return;
      try { lock = await navigator.wakeLock?.request('screen'); } catch { /* not allowed */ }
    };
    request();
    document.addEventListener('visibilitychange', request);
    return () => {
      document.removeEventListener('visibilitychange', request);
      lock?.release();
    };
  }, []);
}

export default function Viewer({ id }) {
  const { status, view, scorerLive } = useSubscriber(id);
  useWakeLock();
  const [sharing, setSharing] = useState(false);

  let state = status;
  let label = status === 'connecting' ? 'Connecting' : 'Offline, retrying';
  if (status === 'online') {
    state = scorerLive ? 'online' : 'waiting';
    label = scorerLive ? 'Live' : 'Waiting for the scorer';
  }

  return (
    <div className="viewer">
      <TopBar state={state} label={label}>
        <button type="button" className="btn small" aria-label="Share" onClick={() => setSharing(true)}><Share2 /><span>Share</span></button>
        {document.fullscreenEnabled && (
          <button
            type="button"
            className="btn small"
            aria-label="Full screen"
            onClick={() => (document.fullscreenElement ? document.exitFullscreen() : document.documentElement.requestFullscreen())}
          >
            <Maximize /><span>Full screen</span>
          </button>
        )}
      </TopBar>
      <main className="stage">
        {view ? <Board view={view} /> : (
          <div className="empty">
            <h1>No score yet</h1>
            <p>The board appears as soon as the scorer is online</p>
          </div>
        )}
      </main>
      {sharing && <ShareDialog link={liveLink(id)} onClose={() => setSharing(false)} />}
    </div>
  );
}
