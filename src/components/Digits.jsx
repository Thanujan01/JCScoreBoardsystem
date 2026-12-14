// Seven-segment lamps, like the cabinets on the wall board.
const T = 2.4;
const h = (x1, x2, y) =>
  `${x1},${y} ${x1 + T / 2},${y - T / 2} ${x2 - T / 2},${y - T / 2} ${x2},${y} ${x2 - T / 2},${y + T / 2} ${x1 + T / 2},${y + T / 2}`;
const v = (x, y1, y2) =>
  `${x},${y1} ${x + T / 2},${y1 + T / 2} ${x + T / 2},${y2 - T / 2} ${x},${y2} ${x - T / 2},${y2 - T / 2} ${x - T / 2},${y1 + T / 2}`;

const SEGMENTS = {
  a: h(1.7, 10.3, 1.4),
  b: v(10.6, 1.6, 9.8),
  c: v(10.6, 10.2, 18.4),
  d: h(1.7, 10.3, 18.6),
  e: v(1.4, 10.2, 18.4),
  f: v(1.4, 1.6, 9.8),
  g: h(1.7, 10.3, 10),
};

const LIT = {
  0: 'abcdef', 1: 'bc', 2: 'abdeg', 3: 'abcdg', 4: 'bcfg',
  5: 'acdfg', 6: 'acdefg', 7: 'abc', 8: 'abcdefg', 9: 'abcdfg', '-': 'g', ' ': '',
};

const CELL = 14.5;
const NARROW = { '.': 4.5, '/': 10 };

export default function Digits({ value, slots = 0, className = '' }) {
  const text = String(value);
  const digitCount = [...text].filter((c) => c in LIT).length;
  const chars = [...' '.repeat(Math.max(0, slots - digitCount)), ...text];

  let x = 0;
  const cells = chars.map((c, i) => {
    const at = x;
    x += NARROW[c] ?? CELL;
    if (c === '.') return <circle key={i} className="on" cx={at + 1.4} cy="18.4" r="1.5" />;
    if (c === '/') return <polygon key={i} className="on" points={`${at + 6},1 ${at + 8},1 ${at + 2},19 ${at},19`} />;
    return (
      <g key={i} transform={`translate(${at} 0)`}>
        {Object.entries(SEGMENTS).map(([name, points]) => (
          <polygon key={name} points={points} className={LIT[c]?.includes(name) ? 'on' : 'off'} />
        ))}
      </g>
    );
  });
  const width = x - (CELL - 12);

  return (
    <svg className={`digits ${className}`} viewBox={`0 0 ${width} 20`} style={{ '--ratio': width / 20 }} role="img" aria-label={text.trim()}>
      {cells}
    </svg>
  );
}
