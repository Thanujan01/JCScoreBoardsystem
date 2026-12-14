// Scorer dashboard (index.html).
import { StrictMode } from 'react';
import { createRoot } from 'react-dom/client';
import './setup.js';
import Scorer from './Scorer.jsx';
import AdminGate from './components/AdminGate.jsx';
import { isFirebaseConfigured } from './firebase/config.js';

// Without Firebase settings the scorer opens directly, as before.
const app = isFirebaseConfigured
  ? <AdminGate>{(signOut) => <Scorer onSignOut={signOut} />}</AdminGate>
  : <Scorer />;

// Viewer links shared before the live page existed still work.
if (location.hash.startsWith('#watch=')) {
  location.replace(new URL(`live.html${location.hash}`, location.href));
} else {
  createRoot(document.getElementById('root')).render(<StrictMode>{app}</StrictMode>);
}
