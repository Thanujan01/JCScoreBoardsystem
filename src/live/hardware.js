// The score as ready made text for the LED cabinets. The ESP32 does no cricket
// logic: it copies each value to the panels set to show it.
// The order is fixed: Esp32/RX_panel/cabinet.h (CAB_FIELD) and Gateway/web_gw.h use the same one.
import { overs, INNINGS } from '../cricket/engine.js';

// The panel fonts only have the basic English characters.
const panelText = (s) => String(s).replace(/[^ -~]/g, '?').slice(0, 40);

export function hardwareFields(view) {
  const score = view.slots[view.cur];
  const batter = (i) => {
    const { n, r } = view.bat[i];                 // runs only: balls faced stay on the web pages
    return [n && view.s === i ? `>${n}` : n, r];
  };
  const innings = INNINGS.map((id) => {
    const { r, w } = view.slots[id];
    return r || w || view.cur === id ? `${r}/${w}` : '-';
  });
  return [
    score.r, score.w, view.extras,
    ...batter(0), ...batter(1),
    overs(view.balls), overs(view.day),
    view.bw.n, overs(view.bw.balls), view.bw.r, view.bw.w,
    view.teams.A, view.teams.B,
    ...innings,
  ].map(panelText);
}

export const hardwareBody = (seq, view) => [seq, ...hardwareFields(view)].join('\n');
