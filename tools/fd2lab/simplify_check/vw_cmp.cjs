// Compare the page's Visvalingam port with Bostock's own simplify.js (run as is, with a stub d3 whose projection is
// the identity): every point's effective area z, for every shape (all rings of a shape in one MultiPolygon)
const load = require('./load.cjs'), fs = require('fs');
const m = load();
const SRC = 'C:/Users/yakuruto/AppData/Local/Temp/claude/s/586113140868/scratchpad/simp_src/simplify.js';
global.d3 = {geo: {albers: () => (p => [p[0], p[1]])}};
new Function(fs.readFileSync(SRC, 'utf8'))();   // defines d3.simplify
let pts = 0, bad = 0;
for (const [name] of m.SHAPES) {
  const raw = m.rawOf(name), closed = raw.map(r => r.concat([r[0]]));
  const ref = d3.simplify().projection(p => [p[0], p[1]])({type: 'MultiPolygon', coordinates: [closed.map(r => r.map(p => p.slice()))]}).coordinates[0];
  const got = m.Simplify.visvalingam(closed);
  ref.forEach((ring, ri) => ring.forEach((p, k) => {
    pts++;
    const q = got[ri][k];
    if (p[0] !== q[0] || p[1] !== q[1] || p[2] !== q[2]) { bad++; if (bad <= 10) console.log('DIFF', name, ri, k, p, q); }
  }));
}
console.log('points', pts, 'differ', bad);
