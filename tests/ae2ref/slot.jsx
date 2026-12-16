// A thin slot next to a bar: does the line of the slot's far wall come out on the other side of the bar?
// Shape: a bar x 60-80 (20 wide), a slot x 80-84 (4 wide) down to y 130, the body x 84-140; y 40-160. The path starts at
// the top of the slot's right wall and runs down it first, so early in the trim only that wall is drawn (the bar's left
// side comes late). Border 30 px outside, butt caps, round joins. Comps (121 frames, trim end 0 -> 100 %):
//   slotT: Trim Paths -> Stroke 60 under the fill (AE's trim of the contour itself)
//   slotO: Offset Paths 15 (round) -> Trim Paths -> Stroke 30 (AE's trim of the border's centre line)
//   slotF: Fuchidory2, size 30 (needs dist/Fuchidory2.aex in AE's plug-ins)
// -> <frames>/slotT_#####.tif, slotO_..., slotF_...
(function () {
    var outDir = $.getenv("FUCHIDORY_TEST_DIR"), framesDir = $.getenv("FUCHIDORY_FRAMES_DIR");
    var logFile = new File(outDir + "/jsx.log"); logFile.encoding = "UTF-8";
    function log(s) { logFile.open("a"); logFile.writeln(s); logFile.close(); }
    log("start");
    try {
        app.beginSuppressDialogs(); app.newProject(); app.project.bitsPerChannel = 8; app.project.gpuAccelType = GpuAccelType.SOFTWARE;
        var W = 200, H = 200, NF = 121, dt = 1 / 24;
        var SL = [[84, 40], [84, 130], [80, 130], [80, 40], [60, 40], [60, 160], [140, 160], [140, 40]];
        var P = { size: 6, color: 13, trimOn: 23, trimEnd: 25, cap: 39 };
        function pad4(n) { var s = String(n); while (s.length < 4) s = "0" + s; return s; }
        function param(fx, k) { var p = fx.property("YK Fuchidory2-" + pad4(P[k])); if (!p) throw new Error("no param " + k); return p; }
        function addPath(root, Q) { var sh = new Shape(); sh.vertices = Q; sh.closed = true; root.addProperty("ADBE Vector Shape - Group").property("ADBE Vector Shape").setValue(sh); }
        function layer(comp) { var L = comp.layers.addShape(); L.property("ADBE Transform Group").property("ADBE Position").setValue([0, 0]);
            return [L, L.property("ADBE Root Vectors Group").addProperty("ADBE Vector Group").property("ADBE Vectors Group")]; }
        var rq = app.project.renderQueue, tpl = null;
        var C = ["slotT", "slotO", "slotF"];
        for (var c = 0; c < C.length; c++) {
            var comp = app.project.items.addComp(C[c], W, H, 1, NF * dt, 24);
            if (C[c] == "slotF") {
                var lf = layer(comp); addPath(lf[1], SL); lf[1].addProperty("ADBE Vector Graphic - Fill").property("ADBE Vector Fill Color").setValue([0, 0, 1, 1]);
                var fx = lf[0].property("ADBE Effect Parade").addProperty("YK Fuchidory2");
                param(fx, "size").setValue(30); param(fx, "color").setValue([1, 0, 0]); param(fx, "trimOn").setValue(1); param(fx, "cap").setValue(1);
                var te = param(fx, "trimEnd"); te.setValueAtTime(0, 0); te.setValueAtTime(120 * dt, 100);
            } else {
                var g = layer(comp)[1]; addPath(g, SL);
                if (C[c] == "slotO") { var o = g.addProperty("ADBE Vector Filter - Offset"); o.property("ADBE Vector Offset Line Join").setValue(2); o.property("ADBE Vector Offset Amount").setValue(15); }
                var t = g.addProperty("ADBE Vector Filter - Trim"), e = t.property("ADBE Vector Trim End");
                e.setValueAtTime(0, 0); e.setValueAtTime(120 * dt, 100);
                var s = g.addProperty("ADBE Vector Graphic - Stroke"); s.property("ADBE Vector Stroke Color").setValue([1, 0, 0, 1]);
                s.property("ADBE Vector Stroke Line Cap").setValue(1); s.property("ADBE Vector Stroke Line Join").setValue(2);
                s.property("ADBE Vector Stroke Width").setValue(C[c] == "slotO" ? 30 : 60);
                var top = layer(comp)[1]; addPath(top, SL); top.addProperty("ADBE Vector Graphic - Fill").property("ADBE Vector Fill Color").setValue([0, 0, 1, 1]);
            }
            var item = rq.items.add(comp), om = item.outputModule(1);
            if (!tpl) { var all = om.templates; for (var k2 = 0; k2 < all.length; k2++) if (/TIFF/i.test(all[k2]) && /アルファ|Alpha/i.test(all[k2])) tpl = all[k2]; }
            om.applyTemplate(tpl); om.file = new File(framesDir + "/" + C[c] + "_[#####].tif");
        }
        app.project.save(new File(outDir + "/slot.aep")); app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES);
        log("done");
    } catch (x) { log("EXCEPTION " + x.message + " line " + x.line); try { app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES); } catch (y) {} }
})();
