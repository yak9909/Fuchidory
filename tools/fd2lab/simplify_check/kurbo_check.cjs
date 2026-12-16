// Check the page's kurbo flatten port two ways (kurbo itself is Rust and cannot run here):
// 1. quadratics: against the blog's own JS (flatten-quadbez.md: QuadBez.my_subdiv), same count and t values
// 2. cubics (the Potrace curves of every shape): the Hausdorff-like distance from the curve to its polyline <= tolerance
const load = require('./load.cjs'), fs = require('fs');
const m = load();
const md = fs.readFileSync('C:/Users/yakuruto/AppData/Local/Temp/claude/s/586113140868/scratchpad/simp_src/flatten-quadbez.md', 'utf8').replace(/\r\n/g, '\n');
const js = md.slice(md.indexOf('class Point {'), md.indexOf('class QuadUi {'));
const blog = new Function(js + '\nreturn {QuadBez, Point};')();
// 1. quadratics
let qn = 0, qbad = 0, maxdt = 0;
let seed = 12345; const rnd = () => (seed = (seed * 1103515245 + 12345) % 2147483648) / 2147483648;
for (let k = 0; k < 2000; k++) {
  const p = Array.from({length: 6}, () => rnd() * 200), tol = [0.1, 0.25, 1, 3, 10][k % 5];
  const qb = new blog.QuadBez(...p), params = qb.map_to_basic();
  if (Math.sign(params.x0) !== Math.sign(params.x2)) continue;   // kurbo's cusp case differs from the blog on purpose
  qn++;
  const ref = qb.my_subdiv(tol), pts = [];
  m.Simplify.flatten([{t: 'M', p: {x: p[0], y: p[1]}}, {t: 'Q', p1: {x: p[2], y: p[3]}, p2: {x: p[4], y: p[5]}}], tol, (t, q) => { if (t === 'L') pts.push(q); });
  if (pts.length !== ref.length - 1) { qbad++; continue; }
  for (let i = 1; i < ref.length - 1; i++) { const e = qb.eval(ref[i]); maxdt = Math.max(maxdt, Math.hypot(e.x - pts[i - 1].x, e.y - pts[i - 1].y)); }
}
console.log('quadratics', qn, 'count differs', qbad, 'max point distance', maxdt.toExponential(2));
// 2. cubics from Potrace
const cub = (c, t) => { const s = 1 - t; return {x: s * s * s * c[0].x + 3 * s * s * t * c[1].x + 3 * s * t * t * c[2].x + t * t * t * c[3].x, y: s * s * s * c[0].y + 3 * s * s * t * c[1].y + 3 * s * t * t * c[2].y + t * t * t * c[3].y}; };
const segDist = (p, a, b) => { const ex = b.x - a.x, ey = b.y - a.y, l2 = ex * ex + ey * ey; let t = l2 > 0 ? ((p.x - a.x) * ex + (p.y - a.y) * ey) / l2 : 0; t = Math.max(0, Math.min(1, t)); return Math.hypot(a.x + ex * t - p.x, a.y + ey * t - p.y); };
for (const tol of [0.1, 0.5, 1, 2, 5, 10, 20]) {
  let worst = 0, ncub = 0, nseg = 0;
  for (const [name] of m.SHAPES) {
    for (const p of m.Simplify.potrace(m.bitmapOf(name), m.W, m.H, 2, 'minority', {alphamax: 1.0, opticurve: true, opttolerance: 0.2})) {
      const fc = p.fcurve; let last = fc.c[fc.n - 1][2];
      for (let i = 0; i < fc.n; i++) {
        const c = fc.c[i];
        if (fc.tag[i] === 'curveto') {
          ncub++;
          const poly = [last];
          m.Simplify.flatten([{t: 'M', p: last}, {t: 'C', p1: c[0], p2: c[1], p3: c[2]}], tol, (t, q) => { if (t === 'L') poly.push(q); });
          nseg += poly.length - 1;
          const cc = [last, c[0], c[1], c[2]];
          for (let k = 0; k <= 400; k++) { const q = cub(cc, k / 400); let d = Infinity; for (let j = 0; j + 1 < poly.length; j++) d = Math.min(d, segDist(q, poly[j], poly[j + 1])); worst = Math.max(worst, d / tol); }
        }
        last = c[2];
      }
    }
  }
  console.log('tolerance', tol, 'cubics', ncub, 'segments', nseg, 'max distance / tolerance', worst.toFixed(3));
}
