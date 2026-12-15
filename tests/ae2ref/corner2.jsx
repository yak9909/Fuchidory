// AE's own Offset Paths -> Trim Paths -> Stroke at corners (no plug-in), against Trim Paths -> Stroke under the fill.
// Shapes: Fuchidory2's contours of the test square (convex corner at 12.5 %) and of the L (concave corner at 18.8 %).
// Border 30 px outside: offset 15 (round) + stroke 30, or stroke 60 under the fill. Butt caps, round joins.
// Comps (121 frames, trim end 0 -> 100 %): sqT / sqO the square, LT / LO the L; T: trim -> stroke 60 under the fill,
// O: offset -> trim -> stroke 30.
(function () {
    var outDir = $.getenv("FUCHIDORY_TEST_DIR"), framesDir = $.getenv("FUCHIDORY_FRAMES_DIR");
    var logFile = new File(outDir + "/jsx.log"); logFile.encoding = "UTF-8";
    function log(s) { logFile.open("a"); logFile.writeln(s); logFile.close(); }
    log("start");
    try {
        app.beginSuppressDialogs(); app.newProject(); app.project.bitsPerChannel = 8; app.project.gpuAccelType = GpuAccelType.SOFTWARE;
        var W = 260, H = 260, NF = 121, dt = 1 / 24;
        var SQ = [[130, 70], [189.5, 70], [190, 70.5], [190, 189.5], [189.5, 190], [70.5, 190], [70, 189.5], [70, 70.5], [70.5, 70]];
        var LL = [[100, 70], [129.5, 70], [130, 70.5], [130, 129.5], [130.5, 130], [189.5, 130], [190, 130.5], [190, 189.5], [189.5, 190], [70.5, 190], [70, 189.5], [70, 70.5], [70.5, 70]];
        function addPath(root, P) { var sh = new Shape(); sh.vertices = P; sh.closed = true; root.addProperty("ADBE Vector Shape - Group").property("ADBE Vector Shape").setValue(sh); }
        function layer(comp) { var L = comp.layers.addShape(); L.property("ADBE Transform Group").property("ADBE Position").setValue([0, 0]);
            return L.property("ADBE Root Vectors Group").addProperty("ADBE Vector Group").property("ADBE Vectors Group"); }
        var rq = app.project.renderQueue, tpl = null;
        var C = [["sqT", SQ, false, 0, 100], ["sqO", SQ, true, 0, 100], ["LT", LL, false, 0, 100], ["LO", LL, true, 0, 100]];
        for (var c = 0; c < C.length; c++) {
            var comp = app.project.items.addComp(C[c][0], W, H, 1, NF * dt, 24);
            var g = layer(comp); addPath(g, C[c][1]);
            if (C[c][2]) { var o = g.addProperty("ADBE Vector Filter - Offset"); o.property("ADBE Vector Offset Line Join").setValue(2); o.property("ADBE Vector Offset Amount").setValue(15); }
            var t = g.addProperty("ADBE Vector Filter - Trim"), e = t.property("ADBE Vector Trim End");
            e.setValueAtTime(0, C[c][3]); e.setValueAtTime(120 * dt, C[c][4]);
            var s = g.addProperty("ADBE Vector Graphic - Stroke"); s.property("ADBE Vector Stroke Color").setValue([1, 0, 0, 1]);
            s.property("ADBE Vector Stroke Line Cap").setValue(1); s.property("ADBE Vector Stroke Line Join").setValue(2);
            s.property("ADBE Vector Stroke Width").setValue(C[c][2] ? 30 : 60);
            var top = layer(comp); addPath(top, C[c][1]); var fl = top.addProperty("ADBE Vector Graphic - Fill"); fl.property("ADBE Vector Fill Color").setValue([0, 0, 1, 1]);
            var item = rq.items.add(comp), om = item.outputModule(1);
            if (!tpl) { var all = om.templates; for (var k2 = 0; k2 < all.length; k2++) if (/TIFF/i.test(all[k2]) && /アルファ|Alpha/i.test(all[k2])) tpl = all[k2]; }
            om.applyTemplate(tpl); om.file = new File(framesDir + "/" + C[c][0] + "_[#####].tif");
        }
        app.project.save(new File(outDir + "/corner2.aep")); app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES);
        log("done");
    } catch (x) { log("EXCEPTION " + x.message + " line " + x.line); try { app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES); } catch (y) {} }
})();
