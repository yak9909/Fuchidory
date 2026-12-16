// Compare the page's A4.polygonize (and A4.roughen) with the old preview's own code, loaded straight from
// tools/preview/fuchidory_preview.html (its helpers 142-151 and the line ranges the page copied), on every shape with
// several settings, called as the page calls it (identity transforms, preS 1.5, slack size/2, farL size)
const load = require('./load.cjs'), fs = require('fs');
const m = load();
const src = fs.readFileSync('A:/MyProjects/After Effects/Plugin Project/Fuchidory/tools/preview/fuchidory_preview.html', 'utf8').replace(/\r\n/g, '\n').split('\n');
const take = (a, b) => src.slice(a - 1, b).join('\n');
const ref = new Function([take(142, 143), take(255, 331), take(333, 360), take(406, 562), 'return {polygonize, vnoise3};'].join('\n'))();
const I6 = [1, 0, 0, 1, 0, 0], flat = r => r.flatMap(p => [p[0], p[1]]);
const SETS = [];
for (const eps of [0.5, 3, 6, 15, 30]) for (const corner of [45, 180]) SETS.push({polySimplify: eps, polyCorner: corner, polyRough: 0, polyDetail: 0, polyMotion: 'fixed', polySpeed: 1, polyHold: 3, polySeed: 1});
SETS.push({polySimplify: 6, polyCorner: 45, polyRough: 6, polyDetail: 2, polyMotion: 'boil', polySpeed: 1, polyHold: 3, polySeed: 7});
SETS.push({polySimplify: 10, polyCorner: 60, polyRough: 12, polyDetail: 0, polyMotion: 'smooth', polySpeed: 2.5, polyHold: 3, polySeed: 42});
let cases = 0, bad = 0;
for (const [name] of m.SHAPES) for (const A of SETS) for (const frame of [0, 7, 40]) for (const size of [30]) {
  cases++;
  const loops = m.rawOf(name).map(flat);
  const a = m.A4.polygonize(loops, A, I6, I6, frame, true, 1.5, 0.5 * size, size);
  const b = ref.polygonize(loops, A, I6, I6, frame, true, 1.5, 0.5 * size, size);
  const same = a.length === b.length && a.every((l, i) => l.length === b[i].length && l.every((v, k) => v === b[i][k]));
  if (!same) { bad++; if (bad <= 5) console.log('DIFF', name, JSON.stringify(A), frame); }
}
// roughen = polygonize's detail and rough lines: compare with a loop polygonize leaves as is at a tiny tolerance?
// (it cannot be isolated there), so check it against the same expression written from lines 548-553 with sv = null
let rc = 0, rbad = 0;
for (const [name] of m.SHAPES) for (const A of SETS.slice(-2)) for (const frame of [0, 5, 33]) {
  rc++;
  const eps = Math.max(0.25, A.polySimplify), cell = Math.max(6, eps * 2);
  let tt = 0; if (A.polyMotion === 'smooth') tt = A.polySpeed * frame / 30; else if (A.polyMotion === 'boil') tt = Math.floor(frame / Math.max(1, A.polyHold)) * 1.618;
  for (const r of m.rawOf(name)) {
    let v = flat(r); const detail = Math.max(0, Math.round(A.polyDetail));
    if (detail > 0) { const o = [], mm = v.length / 2; for (let i = 0; i < mm; i++) { const j = (i + 1) % mm; for (let k = 0; k <= detail; k++) { const t = k / (detail + 1); o.push(v[2 * i] + (v[2 * j] - v[2 * i]) * t, v[2 * i + 1] + (v[2 * j + 1] - v[2 * i + 1]) * t); } } v = o; }
    for (let i = 0; i < v.length; i += 2) { const x = v[i] / cell, y = v[i + 1] / cell; v[i] += A.polyRough * ref.vnoise3(x, y, tt, A.polySeed * 2 + 1); v[i + 1] += A.polyRough * ref.vnoise3(x + 71.3, y - 37.9, tt + 13.1, A.polySeed * 2 + 2); }
    const g = m.A4.roughen(flat(r), A, frame, A.polySimplify);
    if (g.length !== v.length || g.some((x, i) => x !== v[i])) rbad++;
  }
}
console.log('polygonize cases', cases, 'differ', bad, '| roughen cases', rc, 'differ', rbad);
