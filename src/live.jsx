// Public live score (live.html). It can only read the score.
import { StrictMode, useEffect, useState } from 'react';
import { createRoot } from 'react-dom/client';
import './setup.js';
import Viewer from './Viewer.jsx';
import TopBar from './components/TopBar.jsx';
import { matchFromAddress } from './live/match.js';

function Live() {
  const [id, setId] = useState(matchFromAddress);
  useEffect(() => {
    const onChange = () => setId(matchFromAddress());
    window.addEventListener('hashchange', onChange);
    return () => window.removeEventListener('hashchange', onChange);
  }, []);

  if (id) return <Viewer id={id} />;
  return (
    <div className="viewer">
      <TopBar state="waiting" label="No match selected" />
      <main className="stage">
        <div className="empty">
          <h1>No match to show</h1>
          <p>Open the link or scan the QR code shared by the scorer</p>
        </div>
      </main>
    </div>
  );
}

createRoot(document.getElementById('root')).render(<StrictMode><Live /></StrictMode>);
