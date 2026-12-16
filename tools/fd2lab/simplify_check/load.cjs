// Load the page's simplify block and shape helpers into node (no DOM): returns {Simplify, SHAPES, rawOf, bitmapOf, W, H}
const fs = require('fs');
const PAGE = 'A:/MyProjects/After Effects/Plugin Project/Fuchidory/tools/fd2lab/artifact/index.html';
function cut(src, a, b) { const i = src.indexOf(a); const j = src.indexOf(b, i); if (i < 0 || j < 0) throw new Error('marker ' + a); return src.slice(i, j + b.length); }
module.exports = function load() {
  const src = fs.readFileSync(PAGE, 'utf8').replace(/\r\n/g, '\n');
  const code = [
    'const W = 260, H = 260;',
    cut(src, 'const SHAPES = [', '\n];'),
    cut(src, 'const area2 = l =>', 'return (area2(l) > 0) === cw ? l : l.slice().reverse(); });\n}'),
    cut(src, 'const windFill = (E, ss) =>', 'return f; };'),
    cut(src, 'const edgesOf = loops =>', 'return {E, base}; };'),
    cut(src, '// ==== simplify: begin ====', '// ==== simplify: end ===='),
    'return {Simplify, A4, SHAPES, W, H, withHoles, windFill, edgesOf};',
  ].join('\n');
  const m = new Function(code)();
  m.rawOf = name => m.SHAPES.find(s => s[0] === name)[2].map(p => p.split(' ').map(q => q.split(',').map(Number)));
  m.bitmapOf = name => {   // as the page: the original shape filled at one sample per pixel, Potrace orientation
    const fill1 = m.windFill(m.edgesOf(m.withHoles(m.rawOf(name))).E, 1), bm = new Uint8Array(m.W * m.H);
    for (let y = 0; y < m.H; y++) for (let x = 0; x < m.W; x++) bm[(m.H - 1 - y) * m.W + x] = fill1[y * m.W + x];
    return bm;
  };
  return m;
};
