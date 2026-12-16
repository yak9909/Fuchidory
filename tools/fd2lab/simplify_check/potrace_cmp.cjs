// Compare the page's Potrace port with the original C (potrace_drv.exe) on every shape's bitmap (as the page makes
// it): paths matched by sign and first lattice point (pathlist_to_tree only reorders), then len, po, the polygon's
// vertices, and the final curve (opticurve's result: tag and the three points of each segment)
const load = require('./load.cjs'), fs = require('fs'), cp = require('child_process');
const m = load(), D = __dirname;
const TAG = {1: 'curveto', 2: 'corner'};
const close = (a, b) => Math.abs(a - b) <= 1e-9 * Math.max(1, Math.abs(a));
let paths = 0, bad = 0, segs = 0;
for (const [name] of m.SHAPES) {
  const bm = m.bitmapOf(name), lines = [m.W + ' ' + m.H];
  for (let y = 0; y < m.H; y++) { let s = ''; for (let x = 0; x < m.W; x++) s += bm[y * m.W + x] ? '1' : '0'; lines.push(s); }
  fs.writeFileSync(D + '/bm.txt', lines.join('\n') + '\n');
  const out = cp.execFileSync(D + '/potrace_drv.exe', [D + '/bm.txt'], {encoding: 'utf8'}).trim().split(/\r?\n/);
  const ref = [];
  for (let i = 0; i < out.length; i += 4) {
    const h = out[i].split(' '), po = out[i + 1].split(' ').slice(1).map(Number), v = out[i + 2].split(' ').slice(1).map(Number);
    const c = out[i + 3].split(' ').slice(1).map(Number), n = c[0], segsR = [];
    for (let k = 0; k < n; k++) { const b = 1 + 7 * k; segsR.push({tag: TAG[c[b]], c: c.slice(b + 1, b + 7)}); }
    ref.push({sign: h[1], x: +h[2], y: +h[3], len: +h[5], m: +h[7], po, v, segs: segsR});
  }
  const got = m.Simplify.potrace(bm, m.W, m.H, 2, 'minority', {alphamax: 1.0, opticurve: true, opttolerance: 0.2});
  if (got.length !== ref.length) { bad++; console.log('COUNT', name, got.length, ref.length); }
  for (const r of ref) {
    paths++;
    const g = got.find(p => p.sign === r.sign && p.pt[0].x === r.x && p.pt[0].y === r.y);
    const gv = g ? g.vertex.flatMap(q => [q.x, q.y]) : null;
    let ok = g && g.len === r.len && g.m === r.m && r.po.every((v, i) => g.po[i] === v) && gv.length === r.v.length && r.v.every((v, i) => close(v, gv[i]));
    if (ok) {
      const fc = g.fcurve;
      ok = fc.n === r.segs.length && r.segs.every((s, k) => { segs++; const c = fc.c[k];
        return fc.tag[k] === s.tag && [c[0].x, c[0].y, c[1].x, c[1].y, c[2].x, c[2].y].every((v, i) => close(v, s.c[i])); });
    }
    if (!ok) { bad++; console.log('DIFF', name, r.sign, r.x, r.y, 'len', r.len, g && g.len, 'm', r.m, g && g.m, 'curve', r.segs.length, g && g.fcurve && g.fcurve.n); }
  }
  console.log(name, 'paths', ref.length, 'polygon', ref.map(r => r.m).join('+'), 'curve segments', ref.map(r => r.segs.length).join('+'));
}
console.log('paths', paths, 'segments', segs, 'differ', bad);
