// Fuchidory2 itself on the shapes of corner2.jsx (the test square and the L), to compare frame by frame with AE's own
// Offset Paths -> Trim Paths -> Stroke there. Size 30 outside, butt ends, red; trim end 0 -> 100 % over 121 frames.
// Comps sqF, LF -> <frames>/sqF_#####.tif, LF_#####.tif. (Needs dist/Fuchidory2.aex in AE's plug-ins.)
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
        var P = { size: 6, color: 13, trimOn: 23, trimEnd: 25, cap: 39 };
        function pad4(n) { var s = String(n); while (s.length < 4) s = "0" + s; return s; }
        function param(fx, k) { var p = fx.property("YK Fuchidory2-" + pad4(P[k])); if (!p) throw new Error("no param " + k); return p; }
        var rq = app.project.renderQueue, tpl = null;
        var C = [["sqF", SQ], ["LF", LL]];
        for (var c = 0; c < C.length; c++) {
            var comp = app.project.items.addComp(C[c][0], W, H, 1, NF * dt, 24);
            var L = comp.layers.addShape(); L.property("ADBE Transform Group").property("ADBE Position").setValue([0, 0]);
            var g = L.property("ADBE Root Vectors Group").addProperty("ADBE Vector Group").property("ADBE Vectors Group");
            var sh = new Shape(); sh.vertices = C[c][1]; sh.closed = true; g.addProperty("ADBE Vector Shape - Group").property("ADBE Vector Shape").setValue(sh);
            g.addProperty("ADBE Vector Graphic - Fill").property("ADBE Vector Fill Color").setValue([0, 0, 1, 1]);
            var fx = L.property("ADBE Effect Parade").addProperty("YK Fuchidory2");
            param(fx, "size").setValue(30); param(fx, "color").setValue([1, 0, 0]); param(fx, "trimOn").setValue(1); param(fx, "cap").setValue(1);
            var te = param(fx, "trimEnd"); te.setValueAtTime(0, 0); te.setValueAtTime(120 * dt, 100);
            var item = rq.items.add(comp), om = item.outputModule(1);
            if (!tpl) { var all = om.templates; for (var k2 = 0; k2 < all.length; k2++) if (/TIFF/i.test(all[k2]) && /アルファ|Alpha/i.test(all[k2])) tpl = all[k2]; }
            om.applyTemplate(tpl); om.file = new File(framesDir + "/" + C[c][0] + "_[#####].tif");
        }
        app.project.save(new File(outDir + "/corner_fd2.aep")); app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES);
        log("done");
    } catch (x) { log("EXCEPTION " + x.message + " line " + x.line); try { app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES); } catch (y) {} }
})();
