// Fuchidory2 in After Effects (docs/superpowers/plans/2026-12-16-fuchidory2.md, Task 10).
// A new 8 bpc project, 1920x1080 24 fps. Layer 1 (text, drifting 0.37 / 0.21 px a frame) carries Fuchidory2:
//   0-47  trim end 0 -> 100 % (round caps, gradient along x2)      48-71  trim start 0 -> 100 % (butt, solid)
//   72-95 trim offset 0 -> 360 deg, 0-40 %, individually, projecting caps
//   96-    held combinations (dashes with trimming, inside / centre, miter, composites, sizes)
// Layer 2: a star-like shape layer with Fuchidory2 (trim end 0 -> 100 %, miter).
// Saves test_8.aep (all frames), test_16.aep and test_32.aep (frames 0-2 at 16 / 32 bpc). Render queue: TIFF with alpha,
// <frames>/f<bpc>_[#####].tif. Writes <dir>/combos.txt. jsx.log ends with "done".
// Parameters by match name "YK Fuchidory2-NNNN" (NNNN = the P_ index in src2/host/fuchidory2.cpp).
(function () {
    var outDir = $.getenv("FUCHIDORY_TEST_DIR");
    var framesDir = $.getenv("FUCHIDORY_FRAMES_DIR") || outDir;
    var logFile = new File(outDir + "/jsx.log"); logFile.encoding = "UTF-8";
    function log(s) { logFile.open("a"); logFile.writeln(s); logFile.close(); }
    log("start");
    var P = { thresh: 2, smooth: 3, position: 5, size: 6, distance: 7, join: 8, miter: 9, aa: 10,
              fill: 12, color: 13, colorA: 14, colorB: 15, interp: 16, repeat: 17, goff: 18, seam: 19, gbase: 20,
              trimOn: 23, trimStart: 24, trimEnd: 25, trimOff: 26, trimMulti: 27, trimOrder: 28, trimAngle: 29, trimDir: 30,
              dashOn: 33, dashLen: 34, dashGap: 35, dashOff: 36, dashFit: 37, cap: 39, compMode: 41, strokeOp: 42, srcOp: 43 };
    function pad4(n) { var s = String(n); while (s.length < 4) s = "0" + s; return s; }
    function param(fx, k) { var p = fx.property("YK Fuchidory2-" + pad4(P[k])); if (!p) throw new Error("no param " + k + " (" + P[k] + ")"); return p; }
    var held = [
        { trimOn: 1, trimStart: 10, trimEnd: 80, dashOn: 1, dashLen: 30, dashGap: 12, cap: 2 },
        { trimOn: 1, trimStart: 0, trimEnd: 60, dashOn: 1, dashLen: 20, dashGap: 0, cap: 1 },
        { position: 3, size: 10, trimOn: 1, trimEnd: 70, cap: 2 },
        { position: 2, size: 30, join: 2, miter: 6, trimOn: 1, trimEnd: 55, cap: 3 },
        { join: 3, size: 24, trimOn: 1, trimStart: 30, trimEnd: 90, cap: 1 },
        { compMode: 2, size: 12, trimOn: 1, trimEnd: 65 },
        { compMode: 3, position: 2, size: 20 },
        { size: 0 },
        { size: 200, trimOn: 1, trimEnd: 40, cap: 2 },
        { trimOn: 1, trimStart: 50, trimEnd: 50, cap: 2 },
        { fill: 2, repeat: 3, seam: 40, trimOn: 1, trimStart: 0, trimEnd: 100, trimOff: 90 },
        { fill: 2, repeat: 1, gbase: 2, trimOn: 1, trimMulti: 2, trimStart: 5, trimEnd: 75, trimOrder: 2, trimDir: 2, cap: 2 },
        { aa: 0, trimOn: 1, trimEnd: 50, cap: 2 },
        { distance: 12, size: 10, trimOn: 1, trimEnd: 85, cap: 3 }
    ];
    var NF = 96 + held.length, lines = [];
    try {
        app.beginSuppressDialogs();
        app.newProject();
        app.project.bitsPerChannel = 8;
        var comp = app.project.items.addComp("fd2", 1920, 1080, 1, NF / 24, 24);
        var dt = comp.frameDuration, LIN = KeyframeInterpolationType.LINEAR, HOLD = KeyframeInterpolationType.HOLD;
        var A = comp.layers.addText("やくるとごはん Fuchidory 8%");
        var tp = A.property("ADBE Text Properties").property("ADBE Text Document"); var td = tp.value;
        td.font = "TsukuGoPro-U"; td.fontSize = 150; td.fillColor = [0.1, 0.1, 0.1]; td.applyFill = true; td.justification = ParagraphJustification.CENTER_JUSTIFY; tp.setValue(td);
        var r = A.sourceRectAtTime(0, false);
        A.property("ADBE Transform Group").property("ADBE Anchor Point").setValue([r.left + r.width / 2, r.top + r.height / 2]);
        var ps = A.property("ADBE Transform Group").property("ADBE Position");
        ps.setValueAtTime(0, [940, 380]); ps.setValueAtTime((NF - 1) * dt, [940 + 0.37 * (NF - 1), 380 + 0.21 * (NF - 1)]);
        var fx = A.property("ADBE Effect Parade").addProperty("YK Fuchidory2");
        for (var i = 1; i <= fx.numProperties; i++) log("  param " + i + " " + fx.property(i).matchName + " " + fx.property(i).name);
        var used = { size: 1, fill: 1, repeat: 1, trimOn: 1, trimStart: 1, trimEnd: 1, trimOff: 1, trimMulti: 1, cap: 1 };
        for (var h = 0; h < held.length; h++) for (var k in held[h]) used[k] = 1;
        var defaults = {}; for (var k2 in used) defaults[k2] = param(fx, k2).value;
        // interp: the key's out type; inInterp (default the same): its in type. A linear stretch needs both ends linear
        // between them (an end key whose in type is HOLD makes AE jump to its value right after the previous key)
        function key(k, f, v, interp, inInterp) { var p = param(fx, k); p.setValueAtTime(f * dt, v); var ki = p.nearestKeyIndex(f * dt); p.setInterpolationTypeAtKey(ki, inInterp || interp, interp); }
        // a block of frames [f0, f1]: everything held at base values, except `lin` which moves linearly from a to b
        function block(f0, f1, base, linKey, a, b, what) {
            for (var k3 in used) key(k3, f0, base.hasOwnProperty(k3) ? base[k3] : defaults[k3], HOLD);
            key(linKey, f0, a, LIN, HOLD); key(linKey, f1, b, HOLD, LIN);
            for (var f = f0; f <= f1; f++) lines.push(f + " " + what + " " + linKey + "=" + (a + (b - a) * (f - f0) / (f1 - f0)).toFixed(3));
        }
        block(0, 47, { size: 16, fill: 2, repeat: 2, trimOn: 1, trimStart: 0, cap: 2 }, "trimEnd", 0, 100, "gradient x2, round caps, trim start 0,");
        block(48, 71, { size: 16, trimOn: 1, trimEnd: 100, cap: 1 }, "trimStart", 0, 100, "solid, butt, trim end 100,");
        block(72, 95, { size: 16, trimOn: 1, trimStart: 0, trimEnd: 40, trimMulti: 2, cap: 3 }, "trimOff", 0, 360, "individually, projecting, 0-40 %,");
        for (var j = 0; j < held.length; j++) {
            var f = 96 + j, desc = [];
            for (var k4 in used) { var v = held[j].hasOwnProperty(k4) ? held[j][k4] : defaults[k4]; key(k4, f, v, HOLD); if (held[j].hasOwnProperty(k4)) desc.push(k4 + "=" + v); }
            lines.push(f + " " + desc.join(" "));
        }
        // layer 2: a star shape layer (polygon star, 5 points), Fuchidory2 with miter, trim end 0 -> 100 % over all frames
        var S = comp.layers.addShape();
        var grp = S.property("ADBE Root Vectors Group").addProperty("ADBE Vector Group");
        var star = grp.property("ADBE Vectors Group").addProperty("ADBE Vector Shape - Star");
        star.property("ADBE Vector Star Type").setValue(1); star.property("ADBE Vector Star Points").setValue(5);
        star.property("ADBE Vector Star Outer Radius").setValue(120); star.property("ADBE Vector Star Inner Radius").setValue(50);
        grp.property("ADBE Vectors Group").addProperty("ADBE Vector Graphic - Fill").property("ADBE Vector Fill Color").setValue([0.2, 0.5, 0.9]);
        var sp = S.property("ADBE Transform Group").property("ADBE Position");
        sp.setValueAtTime(0, [960, 800]); sp.setValueAtTime((NF - 1) * dt, [960 + 0.37 * (NF - 1), 800 + 0.21 * (NF - 1)]);
        var fs = S.property("ADBE Effect Parade").addProperty("YK Fuchidory2");
        param(fs, "size").setValue(14); param(fs, "join").setValue(2); param(fs, "trimOn").setValue(1); param(fs, "cap").setValue(2);
        param(fs, "fill").setValue(2); param(fs, "repeat").setValue(1);
        var te = param(fs, "trimEnd"); te.setValueAtTime(0, 0); te.setValueAtTime((NF - 1) * dt, 100);
        lines.push("layer 2 (all frames): star, miter, round caps, gradient, trim end 0 -> 100 % over all frames");
        var cf = new File(outDir + "/combos.txt"); cf.encoding = "UTF-8"; cf.open("w"); cf.write(lines.join("\n") + "\n"); cf.close();
        var missing = [];
        try { var mf = app.fonts.missingOrSubstitutedFonts; for (var m = 0; m < mf.length; m++) missing.push(mf[m].postScriptName); } catch (e2) { missing.push("(app.fonts not available)"); }
        log("missing fonts: " + (missing.length ? missing.join(",") : "none"));
        if (missing.length) throw new Error("fonts missing in the test AE: " + missing.join(","));
        log("frames " + NF);
        var rq = app.project.renderQueue, tpl = null;
        app.project.gpuAccelType = GpuAccelType.SOFTWARE;
        var runs = [[8, NF], [16, 3], [32, 3]];
        for (var ri = 0; ri < runs.length; ri++) {
            while (rq.numItems > 0) rq.item(1).remove();
            app.project.bitsPerChannel = runs[ri][0];
            var item = rq.items.add(comp); item.timeSpanStart = 0; item.timeSpanDuration = runs[ri][1] * dt;
            var om = item.outputModule(1);
            if (!tpl) { var all = om.templates; for (var t = 0; t < all.length; t++) if (/TIFF/i.test(all[t]) && /アルファ|Alpha/i.test(all[t])) tpl = all[t]; log("output template: " + tpl); }
            om.applyTemplate(tpl);
            om.file = new File(framesDir + "/f" + runs[ri][0] + "_[#####].tif");
            app.project.save(new File(outDir + "/test_" + runs[ri][0] + ".aep"));
            log("saved test_" + runs[ri][0] + ".aep (" + runs[ri][1] + " frames)");
        }
        app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES);
        log("done");
    } catch (e) {
        log("EXCEPTION " + String(e.message) + " (line " + String(e.line) + ")");
        try { app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES); } catch (e3) {}
    }
})();
