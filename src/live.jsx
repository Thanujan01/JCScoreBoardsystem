// Public live score (the site's main page). It can only read the score.
import { StrictMode, useEffect, useState } from 'react';
import { createRoot } from 'react-dom/client';
import './setup.js';
import Viewer from './Viewer.jsx';
import TopBar from './components/TopBar.jsx';
import { currentMatch, matchFromAddress } from './live/match.js';

const LAST = 'jc-sb-live-id';
const last = () => {
  try { return localStorage.getItem(LAST); } catch { return null; }
};

function Live() {
  const [linked, setLinked] = useState(matchFromAddress);
  const [current, setCurrent] = useState(last);
  useEffect(() => {
    const onChange = () => setLinked(matchFromAddress());
    window.addEventListener('hashchange', onChange);
    return () => window.removeEventListener('hashchange', onChange);
  }, []);

  useEffect(() => {
    let timer;
    const look = () => currentMatch().then((found) => {
      if (!found) throw new Error('no match yet');
      setCurrent(found);
      try { localStorage.setItem(LAST, found); } catch { /* storage blocked */ }
    }).catch(() => { timer = setTimeout(look, 10000); });
    look();
    return () => clearTimeout(timer);
  }, []);

  const id = linked || current;
  if (id) return <Viewer id={id} />;
  return (
    <div className="viewer">
      <TopBar state="waiting" label="Waiting for the scorer" />
      <main className="stage">
        <div className="empty">
          <h1>No score yet</h1>
          <p>The board appears when the scorer starts the match</p>
        </div>
      </main>
    </div>
  );
}

createRoot(document.getElementById('root')).render(<StrictMode><Live /></StrictMode>);
