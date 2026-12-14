import Digits from './Digits.jsx';
import { overs, INNINGS } from '../cricket/engine.js';

// The part of the match state that is shown on the board and published.
export const boardView = ({ teams, cur, slots, extras, balls, day, bat, s, bw }) => ({
  teams, cur, slots, extras, balls, day, bat, s, bw,
});

function Cabinet({ label, children, className = '' }) {
  return (
    <div className={`cabinet ${className}`}>
      {label && <div className="lbl">{label}</div>}
      <div className="box">{children}</div>
    </div>
  );
}

function Name({ children, placeholder, strike }) {
  return (
    <div className="box name">
      {strike !== undefined && <span className={`strike${strike ? ' on' : ''}`} aria-label={strike ? 'On strike' : undefined} />}
      <span className={children ? 'who' : 'who empty'} title={children || undefined}>{children || placeholder}</span>
    </div>
  );
}

function Team({ view, k }) {
  return (
    <div className="team">
      <div className="box name team-name"><span className="who">{view.teams[k]}</span></div>
      <div className="pair">
        {INNINGS.filter((id) => id[0] === k).map((id) => {
          const { r, w } = view.slots[id];
          const live = view.cur === id;
          return (
            <Cabinet key={id} label={id[1] === '1' ? '1st innings' : '2nd innings'} className={live ? 'live' : ''}>
              <Digits value={r || w || live ? `${r}/${w}` : '-'} />
            </Cabinet>
          );
        })}
      </div>
    </div>
  );
}

export default function Board({ view }) {
  const score = view.slots[view.cur];
  return (
    <section className="board" aria-label="Scoreboard">
      <header className="board-title">Jaffna College Score Board System</header>
      <div className="wall">
        <div className="g-score">
          <Cabinet label="Total" className="total"><Digits value={score.r} slots={3} /></Cabinet>
          <div className="two">
            <Cabinet label="Wickets"><Digits value={score.w} slots={2} /></Cabinet>
            <Cabinet label="Extras"><Digits value={view.extras} slots={2} /></Cabinet>
          </div>
        </div>

        <div className="g-bat">
          <div className="bat-row head">
            <div className="lbl start">Batsman</div>
            <div className="lbl">Runs (balls)</div>
            <div className="lbl">Overs</div>
          </div>
          {view.bat.map((b, i) => (
            <div className="bat-row" key={i}>
              <Name strike={view.s === i} placeholder={`Batsman ${i + 1}`}>{b.n}</Name>
              <div className="box runs">
                <Digits value={b.r} slots={2} />
                <span className="faced">({b.b})</span>
              </div>
              <div className="over">
                <span className="lbl">{i === 0 ? 'Inn' : 'Day'}</span>
                <div className="box"><Digits value={overs(i === 0 ? view.balls : view.day)} slots={3} /></div>
              </div>
            </div>
          ))}
        </div>

        <div className="g-bowl">
          <div className="bowl-row">
            <div className="cabinet">
              <div className="lbl start">Bowler</div>
              <Name placeholder="Bowler">{view.bw.n}</Name>
            </div>
            <Cabinet label="Overs"><Digits value={overs(view.bw.balls)} slots={2} /></Cabinet>
            <Cabinet label="Runs"><Digits value={view.bw.r} slots={2} /></Cabinet>
            <Cabinet label="Wkts"><Digits value={view.bw.w} slots={1} /></Cabinet>
          </div>
        </div>

        <div className="g-teams">
          <Team view={view} k="A" />
          <Team view={view} k="B" />
        </div>
      </div>
    </section>
  );
}
