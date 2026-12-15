// What After Effects' own shape layers do (no plug-in): the reference for Fuchidory2's trimming and size changes.
// Contours (one per line, x y x y ...) come from fd2_cli (FD2_DUMP=1 FD2_CONTOURS=<file>). Three comps, 1564x451:
//   refC: refB with butt caps
//   refA: Offset Paths (size / 2, round) -> Trim Paths -> Stroke (size)      refB: Trim Paths -> Stroke (2 x size), the fill on top
// frames 0-60: size 2 -> 62 (trim end 35 %); 61-111: size 30, trim end 0 -> 100 %. Round caps and joins.
(function () {
    var outDir = $.getenv("FUCHIDORY_TEST_DIR"), framesDir = $.getenv("FUCHIDORY_FRAMES_DIR");
    var logFile = new File(outDir + "/jsx.log"); logFile.encoding = "UTF-8";
    function log(s) { logFile.open("a"); logFile.writeln(s); logFile.close(); }
    log("start");
    try {
        app.beginSuppressDialogs(); app.newProject(); app.project.bitsPerChannel = 8; app.project.gpuAccelType = GpuAccelType.SOFTWARE;
        var W = 1564, H = 451, NF = 112, dt = 1 / 24;
        var cf = new File(framesDir + "/contours.txt"); cf.open("r"); var loops = cf.read().split("\n"); cf.close();
        function addContours(root) {
            for (var i = 0; i < loops.length; i++) {
                var n = loops[i].split(" "); if (n.length < 6) continue;
                var sh = new Shape(), v = []; for (var k = 0; k + 1 < n.length; k += 2) v.push([parseFloat(n[k]), parseFloat(n[k + 1])]);
                sh.vertices = v; sh.closed = true;
                root.addProperty("ADBE Vector Shape - Group").property("ADBE Vector Shape").setValue(sh);
            }
        }
        function lin(p, f0, a, f1, b) { p.setValueAtTime(f0 * dt, a); p.setValueAtTime(f1 * dt, b); }
        function layer(comp) { var L = comp.layers.addShape(); L.property("ADBE Transform Group").property("ADBE Position").setValue([0, 0]);
            return L.property("ADBE Root Vectors Group").addProperty("ADBE Vector Group").property("ADBE Vectors Group"); }
        function hold(p) { for (var i = 1; i <= p.numKeys; i++) if (Math.abs(p.keyTime(i) - 60 * dt) < 1e-4) p.setInterpolationTypeAtKey(i, KeyframeInterpolationType.LINEAR, KeyframeInterpolationType.HOLD); }
        function sizes(p, f) { lin(p, 0, 2 * f, 60, 62 * f); hold(p); p.setValueAtTime(61 * dt, 30 * f); }
        var rq = app.project.renderQueue, tpl = null;
        for (var c = 0; c < 3; c++) {
            var comp = app.project.items.addComp(["refA", "refB", "refC"][c], W, H, 1, NF * dt, 24);
            var g = layer(comp); addContours(g);
            if (!c) { var o = g.addProperty("ADBE Vector Filter - Offset"); o.property("ADBE Vector Offset Line Join").setValue(2); sizes(o.property("ADBE Vector Offset Amount"), 0.5);
                for (var q = 1; q <= o.numProperties; q++) log("offset " + o.property(q).matchName + " " + o.property(q).value); }
            var t = g.addProperty("ADBE Vector Filter - Trim"); var e = t.property("ADBE Vector Trim End");
            for (var q2 = 1; q2 <= t.numProperties; q2++) log("trim " + t.property(q2).matchName + " " + t.property(q2).value);
            lin(e, 0, 35, 60, 35); hold(e); lin(e, 61, 0, 111, 100);
            // (a new key takes the kind of the key before it: make the moving stretch linear)
            e.setInterpolationTypeAtKey(e.nearestKeyIndex(61 * dt), KeyframeInterpolationType.LINEAR, KeyframeInterpolationType.LINEAR);
            e.setInterpolationTypeAtKey(e.nearestKeyIndex(111 * dt), KeyframeInterpolationType.LINEAR, KeyframeInterpolationType.LINEAR);
            var s = g.addProperty("ADBE Vector Graphic - Stroke"); s.property("ADBE Vector Stroke Color").setValue([1, 0.8, 0.2, 1]);
            s.property("ADBE Vector Stroke Line Cap").setValue(c == 2 ? 1 : 2); s.property("ADBE Vector Stroke Line Join").setValue(2); sizes(s.property("ADBE Vector Stroke Width"), c ? 2 : 1);
            var top = layer(comp); addContours(top); var fl = top.addProperty("ADBE Vector Graphic - Fill"); fl.property("ADBE Vector Fill Color").setValue([0.4, 0.4, 0.4, 1]); fl.property("ADBE Vector Fill Rule").setValue(2);   // even-odd: holes stay open
            var item = rq.items.add(comp), om = item.outputModule(1);
            if (!tpl) { var all = om.templates; for (var k2 = 0; k2 < all.length; k2++) if (/TIFF/i.test(all[k2]) && /アルファ|Alpha/i.test(all[k2])) tpl = all[k2]; }
            om.applyTemplate(tpl); om.file = new File(framesDir + ["/A", "/B", "/C"][c] + "_[#####].tif");
        }
        app.project.save(new File(outDir + "/ref.aep")); app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES);
        log("done");
    } catch (x) { log("EXCEPTION " + x.message + " line " + x.line); try { app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES); } catch (y) {} }
})();
