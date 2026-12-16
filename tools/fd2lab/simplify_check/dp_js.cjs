// Run the page's approxPolyDP port on every ring of every shape (coordinates rounded to float32, as OpenCV's
// Point2f would hold them) for several epsilons; write the inputs and the outputs as JSON for dp_cv.py
const load = require('./load.cjs'), fs = require('fs');
const m = load(), out = [];
const EPS = [0, 0.5, 1, 2, 3, 5, 8, 10, 15, 20, 30, 40, 50];
for (const [name] of m.SHAPES) {
  m.rawOf(name).forEach((ring, ri) => {
    const src = ring.map(p => [Math.fround(p[0]), Math.fround(p[1])]);
    for (const eps of EPS) {
      let res, err = null;
      try { res = m.Simplify.approxPolyDP(src, eps, true); } catch (e) { err = String(e.message); }
      out.push({name, ri, eps, src, res, err});
    }
  });
}
fs.writeFileSync(__dirname + '/dp_js.json', JSON.stringify(out));
console.log('cases', out.length);
