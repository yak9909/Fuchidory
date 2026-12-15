// What After Effects' own shape layers do when Trim Paths' end passes a convex corner (no plug-in).
// The path is Fuchidory2's contour of the test square (tools/fd2/sweep.py shape square; FD2_DUMP=1 FD2_CONTOURS=...),
// starting at (130, 70), clockwise on screen; the corner (190, 70) is at 12.5 % of its length.
// Stroke 60 px (twice the border's size 30) under the fill: what shows is Fuchidory2's "outside" border.
// Comps: cB (butt caps), cR (round caps); round joins. Frames 0-60: trim end 10 % -> 16 % (0.1 % per frame).
(function () {
    var outDir = $.getenv("FUCHIDORY_TEST_DIR"), framesDir = $.getenv("FUCHIDORY_FRAMES_DIR");
    var logFile = new File(outDir + "/jsx.log"); logFile.encoding = "UTF-8";
    function log(s) { logFile.open("a"); logFile.writeln(s); logFile.close(); }
    log("start");
    try {
        app.beginSuppressDialogs(); app.newProject(); app.project.bitsPerChannel = 8; app.project.gpuAccelType = GpuAccelType.SOFTWARE;
        var W = 260, H = 260, NF = 61, dt = 1 / 24;
        var P = [[130, 70], [189.5, 70], [190, 70.5], [190, 189.5], [189.5, 190], [70.5, 190], [70, 189.5], [70, 70.5], [70.5, 70]];
        function addPath(root) { var sh = new Shape(); sh.vertices = P; sh.closed = true; root.addProperty("ADBE Vector Shape - Group").property("ADBE Vector Shape").setValue(sh); }
        function layer(comp) { var L = comp.layers.addShape(); L.property("ADBE Transform Group").property("ADBE Position").setValue([0, 0]);
            return L.property("ADBE Root Vectors Group").addProperty("ADBE Vector Group").property("ADBE Vectors Group"); }
        var rq = app.project.renderQueue, tpl = null;
        for (var c = 0; c < 2; c++) {
            var comp = app.project.items.addComp(["cB", "cR"][c], W, H, 1, NF * dt, 24);
            var g = layer(comp); addPath(g);
            var t = g.addProperty("ADBE Vector Filter - Trim"), e = t.property("ADBE Vector Trim End");
            e.setValueAtTime(0, 10); e.setValueAtTime(60 * dt, 16);
            var s = g.addProperty("ADBE Vector Graphic - Stroke"); s.property("ADBE Vector Stroke Color").setValue([1, 0, 0, 1]);
            s.property("ADBE Vector Stroke Line Cap").setValue(c == 0 ? 1 : 2); s.property("ADBE Vector Stroke Line Join").setValue(2);
            s.property("ADBE Vector Stroke Width").setValue(60);
            var top = layer(comp); addPath(top); var fl = top.addProperty("ADBE Vector Graphic - Fill"); fl.property("ADBE Vector Fill Color").setValue([0, 0, 1, 1]);
            var item = rq.items.add(comp), om = item.outputModule(1);
            if (!tpl) { var all = om.templates; for (var k2 = 0; k2 < all.length; k2++) if (/TIFF/i.test(all[k2]) && /アルファ|Alpha/i.test(all[k2])) tpl = all[k2]; }
            om.applyTemplate(tpl); om.file = new File(framesDir + ["/B", "/R"][c] + "_[#####].tif");
        }
        app.project.save(new File(outDir + "/corner.aep")); app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES);
        log("done");
    } catch (x) { log("EXCEPTION " + x.message + " line " + x.line); try { app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES); } catch (y) {} }
})();
