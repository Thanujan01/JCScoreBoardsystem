import { useEffect, useRef, useState } from 'react';
import { ArrowLeftRight, Redo2, RotateCcw, Send, Undo2 } from 'lucide-react';
import { INNINGS, batterOptions, bowlerOptions, needsNewBowler, overs } from '../cricket/engine.js';

const RUNS = [0, 1, 2, 3, 4, 6];
const EXTRAS = [['wide', 'Wide'], ['noball', 'No ball'], ['bye', 'Bye'], ['legbye', 'Leg bye']];
const TABS = [['score', 'Score'], ['teams', 'Teams'], ['edit', 'Edit']];

function PlayerSelect({ label, value, options, need, onChange }) {
  return (
    <label className="field">
      <span>{label}</span>
      <select className={need ? 'need' : ''} value={value} onChange={(e) => onChange(e.target.value)}>
        <option value="" disabled>{options.length ? 'Select player' : 'No players yet'}</option>
        {value && !options.includes(value) && <option>{value}</option>}
        {options.map((n) => <option key={n}>{n}</option>)}
      </select>
    </label>
  );
}

function ResetButton({ onReset }) {
  const [armed, setArmed] = useState(false);
  useEffect(() => {
    if (!armed) return undefined;
    const t = setTimeout(() => setArmed(false), 3000);
    return () => clearTimeout(t);
  }, [armed]);

  return (
    <button
      type="button"
      className={armed ? 'btn danger' : 'btn quiet'}
      onClick={() => {
        if (armed) onReset();
        setArmed(!armed);
      }}
    >
      <RotateCcw />{armed ? 'Tap to confirm' : 'Reset'}
    </button>
  );
}

function ScoreTab({ history, dispatch }) {
  const S = history.now;
  const need = history.notice?.need ?? [];
  const overDone = needsNewBowler(S);
  const inningsName = (id) => `${id[1] === '1' ? '1st' : '2nd'}, ${S.teams[id[0]]}`;

  return (
    <>
      <div className="fields two-up players">
        {[0, 1].map((i) => (
          <PlayerSelect
            key={i}
            label={`Batsman ${i + 1}${S.s === i && S.bat[i].n ? ', on strike' : ''}`}
            value={S.bat[i].n}
            options={batterOptions(S, i)}
            need={need.includes(`bat${i}`) && !S.bat[i].n}
            onChange={(name) => dispatch({ type: 'batter', index: i, name })}
          />
        ))}
        <PlayerSelect
          label={overDone ? 'New bowler' : 'Bowler'}
          value={overDone ? '' : S.bw.n}
          options={bowlerOptions(S)}
          need={overDone || (need.includes('bowler') && !S.bw.n)}
          onChange={(name) => dispatch({ type: 'bowler', name })}
        />
        <label className="field">
          <span>Live innings</span>
          <select value={S.cur} onChange={(e) => dispatch({ type: 'innings', value: e.target.value })}>
            {INNINGS.map((id) => <option key={id} value={id}>{inningsName(id)}</option>)}
          </select>
        </label>
      </div>

      <div className="pad" role="group" aria-label="Ball result">
        {RUNS.map((n) => (
          <button type="button" key={n} className={n >= 4 ? 'btn run boundary' : 'btn run'} onClick={() => dispatch({ type: 'run', runs: n })}>
            {n}
          </button>
        ))}
        <button type="button" className="btn wicket" onClick={() => dispatch({ type: 'wicket' })}>Wicket</button>
        {EXTRAS.map(([type, label]) => (
          <button type="button" key={type} className="btn" onClick={() => dispatch({ type })}>{label}</button>
        ))}
      </div>

      <div className="tools">
        <button type="button" className="btn quiet" onClick={() => dispatch({ type: 'swap' })}><ArrowLeftRight />Swap strike</button>
        <button type="button" className="btn quiet" disabled={!history.past.length} onClick={() => dispatch({ type: 'undo' })}><Undo2 />Undo</button>
        <button type="button" className="btn quiet" disabled={!history.future.length} onClick={() => dispatch({ type: 'redo' })}><Redo2 />Redo</button>
        <ResetButton onReset={() => dispatch({ type: 'reset' })} />
      </div>
    </>
  );
}

// A draft that follows the match until the user types in it.
function useDraft(source) {
  const [draft, setDraft] = useState(null);
  return [draft ?? source, (patch) => setDraft({ ...(draft ?? source), ...patch }), () => setDraft(null)];
}

function TeamsTab({ history, dispatch }) {
  const S = history.now;
  const [draft, update, clear] = useDraft({
    nameA: S.teams.A, nameB: S.teams.B,
    listA: S.squads.A.join('\n'), listB: S.squads.B.join('\n'),
  });
  const submit = (e) => {
    e.preventDefault();
    dispatch({
      type: 'teams',
      teams: { A: draft.nameA, B: draft.nameB },
      squads: { A: draft.listA.split('\n'), B: draft.listB.split('\n') },
    });
    clear();
  };

  return (
    <form onSubmit={submit}>
      <div className="fields two-up">
        {['A', 'B'].map((k, i) => (
          <div className="fields" key={k}>
            <label className="field">
              <span>Team {i + 1} name</span>
              <input value={draft[`name${k}`]} maxLength={40} onChange={(e) => update({ [`name${k}`]: e.target.value })} />
            </label>
            <label className="field">
              <span>Players, one per line</span>
              <textarea rows={11} value={draft[`list${k}`]} onChange={(e) => update({ [`list${k}`]: e.target.value })} />
            </label>
          </div>
        ))}
      </div>
      <button type="submit" className="btn primary wide-btn"><Send />Send</button>

      {S.out[S.cur].length > 0 && (
        <div className="out">
          <h3>Out this innings</h3>
          <ul>
            {S.out[S.cur].map((n) => (
              <li key={n}>
                <span>{n}</span>
                <button type="button" className="link" onClick={() => dispatch({ type: 'bringBack', name: n })}>Bring back</button>
              </li>
            ))}
          </ul>
        </div>
      )}
    </form>
  );
}

const EDIT_FIELDS = [
  ['total', 'Total runs', 'numeric'],
  ['wickets', 'Wickets, 0 to 10', 'numeric'],
  ['extras', 'Extras', 'numeric'],
  ['overs', 'Overs this innings', 'decimal'],
  ['day', 'Overs today', 'decimal'],
];

function EditTab({ history, dispatch }) {
  const S = history.now;
  const [draft, update, clear] = useDraft({
    total: String(S.slots[S.cur].r), wickets: String(S.slots[S.cur].w), extras: String(S.extras),
    overs: overs(S.balls), day: overs(S.day),
  });
  const sent = useRef(false);
  useEffect(() => {
    // Keep what was typed when the values were refused.
    if (sent.current && !history.notice) clear();
    sent.current = false;
  });
  const submit = (e) => {
    e.preventDefault();
    sent.current = true;
    dispatch({ type: 'edit', values: draft });
  };

  return (
    <form onSubmit={submit}>
      <div className="fields two-up">
        {EDIT_FIELDS.map(([key, label, mode]) => (
          <label className="field" key={key}>
            <span>{label}</span>
            <input inputMode={mode} value={draft[key]} onChange={(e) => update({ [key]: e.target.value })} />
          </label>
        ))}
      </div>
      <p className="hint">Nothing changes on the board until you press Send</p>
      <button type="submit" className="btn primary wide-btn"><Send />Send</button>
    </form>
  );
}

const PANELS = { score: ScoreTab, teams: TeamsTab, edit: EditTab };

export default function Controls({ history, dispatch }) {
  const [tab, setTab] = useState('score');
  const Panel = PANELS[tab];
  return (
    <section className="controls" aria-label="Scorer controls">
      <div className="tabs" role="tablist">
        {TABS.map(([id, label]) => (
          <button type="button" role="tab" key={id} aria-selected={tab === id} onClick={() => setTab(id)}>{label}</button>
        ))}
      </div>
      <div className="panel" role="tabpanel">
        <Panel history={history} dispatch={dispatch} />
      </div>
    </section>
  );
}
