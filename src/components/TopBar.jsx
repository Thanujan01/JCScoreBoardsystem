import { useEffect, useState } from 'react';
import { Moon, Sun } from 'lucide-react';

function ThemeButton() {
  const [theme, setTheme] = useState(() => document.documentElement.dataset.theme);
  useEffect(() => {
    document.documentElement.dataset.theme = theme;
    try { localStorage.setItem('jc-sb-theme', theme); } catch { /* storage blocked */ }
  }, [theme]);
  const next = theme === 'dark' ? 'light' : 'dark';
  return (
    <button type="button" className="icon-btn" aria-label={`Use ${next} page`} title={`Use ${next} page`} onClick={() => setTheme(next)}>
      {theme === 'dark' ? <Sun /> : <Moon />}
    </button>
  );
}

export default function TopBar({ state, label, children }) {
  return (
    <header className="topbar">
      <span className="brand">JC scoreboard</span>
      <span className="status" role="status"><i className={state} />{label}</span>
      <div className="actions">
        {children}
        <ThemeButton />
      </div>
    </header>
  );
}
