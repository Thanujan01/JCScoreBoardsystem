import { useState } from 'react';
import { LogIn } from 'lucide-react';
import { useAdmin } from '../firebase/useAdmin.js';

const MESSAGES = {
  'auth/invalid-credential': 'Username or password is wrong',
  'auth/invalid-email': 'Enter a valid username',
  'auth/too-many-requests': 'Too many attempts. Wait a few minutes',
  'auth/network-request-failed': 'No connection. Check the internet and try again',
};

// Firebase signs in by email, so a username stands for an address. The password
// is only kept by Firebase, never in this website.
const emailFor = (name) => (name.includes('@') ? name : `${name.toLowerCase()}@jcsb.app`);

function SignInForm({ signIn }) {
  const [username, setUsername] = useState('');
  const [password, setPassword] = useState('');
  const [error, setError] = useState('');
  const [busy, setBusy] = useState(false);

  const submit = async (e) => {
    e.preventDefault();
    setBusy(true);
    setError('');
    try {
      await signIn(emailFor(username.trim()), password);
    } catch (err) {
      setError(MESSAGES[err.code] ?? 'Could not sign in');
      setBusy(false);
    }
  };

  return (
    <form className="gate-card fields" onSubmit={submit}>
      <h1>Scorer sign in</h1>
      <label className="field">
        <span>Username</span>
        <input autoComplete="username" autoCapitalize="off" spellCheck="false" required value={username} onChange={(e) => setUsername(e.target.value)} />
      </label>
      <label className="field">
        <span>Password</span>
        <input type="password" autoComplete="current-password" required value={password} onChange={(e) => setPassword(e.target.value)} />
      </label>
      {error && <p className="gate-error" role="alert">{error}</p>}
      <button type="submit" className="btn primary" disabled={busy}><LogIn />{busy ? 'Signing in' : 'Sign in'}</button>
      <a className="link" href="./">Watch the live score instead</a>
    </form>
  );
}

export default function AdminGate({ children }) {
  const { state, retry, signIn, signOut } = useAdmin();

  if (state === 'admin') return children(signOut);
  return (
    <main className="gate">
      {state === 'loading' && <p role="status">Checking sign in</p>}
      {state === 'signedOut' && <SignInForm signIn={signIn} />}
      {(state === 'notAdmin' || state === 'error') && (
        <div className="gate-card fields">
          <h1>{state === 'notAdmin' ? 'This account cannot score' : 'Could not check your account'}</h1>
          <p>{state === 'notAdmin' ? 'Ask the administrator to add it to the security rules' : 'Check the internet and try again'}</p>
          <button type="button" className="btn primary" onClick={retry}>Try again</button>
          <button type="button" className="btn" onClick={signOut}>Sign out</button>
        </div>
      )}
    </main>
  );
}
