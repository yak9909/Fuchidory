// A ring: an outer path and a hole running the other way (one group). Where does Offset Paths move the hole: into the hole (away from the fill)?
// ringO: offset -> trim -> stroke as pair.jsx; ringR: the same with the hole running the same way as the outer path.
// Offset Paths 15 (round) -> Trim Paths (simultaneously) -> Stroke 30, butt; trim end 0 -> 100 % over 121 frames.
// Comps: ringO (hole reversed), ringR (hole the same way round).
// -> <frames>/ringO_#####.tif, ringR_#####.tif
(function () {
    var outDir = $.getenv("FUCHIDORY_TEST_DIR"), framesDir = $.getenv("FUCHIDORY_FRAMES_DIR");
    var logFile = new File(outDir + "/jsx.log"); logFile.encoding = "UTF-8";
    function log(s) { logFile.open("a"); logFile.writeln(s); logFile.close(); }
    log("start");
    try {
        app.beginSuppressDialogs(); app.newProject(); app.project.bitsPerChannel = 8; app.project.gpuAccelType = GpuAccelType.SOFTWARE;
        var W = 220, H = 200, NF = 121, dt = 1 / 24;
        var A = [[30, 30], [190, 30], [190, 170], [30, 170]], B = [[80, 70], [80, 130], [140, 130], [140, 70]], Bs = [[80, 70], [140, 70], [140, 130], [80, 130]];
        function addPath(root, Q) { var sh = new Shape(); sh.vertices = Q; sh.closed = true; root.addProperty("ADBE Vector Shape - Group").property("ADBE Vector Shape").setValue(sh); }
        function group(L) { return L.property("ADBE Root Vectors Group").addProperty("ADBE Vector Group").property("ADBE Vectors Group"); }
        function strokeChain(g) {
            var o = g.addProperty("ADBE Vector Filter - Offset"); o.property("ADBE Vector Offset Line Join").setValue(2); o.property("ADBE Vector Offset Amount").setValue(15);
            var t = g.addProperty("ADBE Vector Filter - Trim"), e = t.property("ADBE Vector Trim End");
            e.setValueAtTime(0, 0); e.setValueAtTime(120 * dt, 100);
            var s = g.addProperty("ADBE Vector Graphic - Stroke"); s.property("ADBE Vector Stroke Color").setValue([1, 0, 0, 1]);
            s.property("ADBE Vector Stroke Line Cap").setValue(1); s.property("ADBE Vector Stroke Line Join").setValue(2);
            s.property("ADBE Vector Stroke Width").setValue(30);
        }
        var rq = app.project.renderQueue, tpl = null;
        var C = ["ringO", "ringR"];
        for (var c = 0; c < C.length; c++) {
            var comp = app.project.items.addComp(C[c], W, H, 1, NF * dt, 24);
            var L = comp.layers.addShape(); L.property("ADBE Transform Group").property("ADBE Position").setValue([0, 0]);
            if (C[c] == "ringO") { var g = group(L); addPath(g, A); addPath(g, B); strokeChain(g); }
            else { var g2 = group(L); addPath(g2, A); addPath(g2, Bs); strokeChain(g2); }
            var T = comp.layers.addShape(); T.property("ADBE Transform Group").property("ADBE Position").setValue([0, 0]);
            var top = group(T); addPath(top, A); addPath(top, B); top.addProperty("ADBE Vector Graphic - Fill").property("ADBE Vector Fill Color").setValue([0, 0, 1, 1]);
            var item = rq.items.add(comp), om = item.outputModule(1);
            if (!tpl) { var all = om.templates; for (var k2 = 0; k2 < all.length; k2++) if (/TIFF/i.test(all[k2]) && /アルファ|Alpha/i.test(all[k2])) tpl = all[k2]; }
            om.applyTemplate(tpl); om.file = new File(framesDir + "/" + C[c] + "_[#####].tif");
        }
        app.project.save(new File(outDir + "/ring.aep")); app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES);
        log("done");
    } catch (x) { log("EXCEPTION " + x.message + " line " + x.line); try { app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES); } catch (y) {} }
})();
