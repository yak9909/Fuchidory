// Compare the page's Potrace port with the original C (potrace_drv.exe) on every shape's bitmap (as the page makes
// it): paths matched by sign and first lattice point (pathlist_to_tree only reorders), then len, po and the vertices
const load = require('./load.cjs'), fs = require('fs'), cp = require('child_process');
const m = load(), D = __dirname;
let paths = 0, bad = 0;
for (const [name] of m.SHAPES) {
  const bm = m.bitmapOf(name), lines = [m.W + ' ' + m.H];
  for (let y = 0; y < m.H; y++) { let s = ''; for (let x = 0; x < m.W; x++) s += bm[y * m.W + x] ? '1' : '0'; lines.push(s); }
  fs.writeFileSync(D + '/bm.txt', lines.join('\n') + '\n');
  const out = cp.execFileSync(D + '/potrace_drv.exe', [D + '/bm.txt'], {encoding: 'utf8'}).trim().split(/\r?\n/);
  const ref = [];
  for (let i = 0; i < out.length; i += 3) {
    const h = out[i].split(' '), po = out[i + 1].split(' ').slice(1).map(Number), v = out[i + 2].split(' ').slice(1).map(Number);
    ref.push({sign: h[1], x: +h[2], y: +h[3], len: +h[5], m: +h[7], po, v});
  }
  const got = m.Simplify.potrace(bm, m.W, m.H);
  if (got.length !== ref.length) { bad++; console.log('COUNT', name, got.length, ref.length); }
  for (const r of ref) {
    paths++;
    const g = got.find(p => p.sign === r.sign && p.pt[0].x === r.x && p.pt[0].y === r.y);
    const gv = g ? g.vertex.flatMap(q => [q.x, q.y]) : null;
    const ok = g && g.len === r.len && g.m === r.m && r.po.every((v, i) => g.po[i] === v) && gv.length === r.v.length && r.v.every((v, i) => Math.abs(v - gv[i]) <= 1e-9 * Math.max(1, Math.abs(v)));
    if (!ok) { bad++; console.log('DIFF', name, r.sign, r.x, r.y, 'len', r.len, g && g.len, 'm', r.m, g && g.m); }
  }
  console.log(name, 'paths', ref.length, 'vertices', ref.map(r => r.m).join('+'));
}
console.log('paths', paths, 'differ', bad);
