// The sweep comp (HANDOFF step 3): a new 8 bpc project, 1920x1080 24 fps, where each frame holds another combination of
// Fuchidory's parameters (extreme sizes, gradients, trim, dashes, polygonize, halftone, composite ...), then a run of
// frames where the time-dependent parameters move on every frame. Every layer also drifts by a fraction of a pixel per
// frame (D-68: the contour must not depend on where the pixel grid falls). A second layer has two Fuchidory stacked
// (D-69: the second one's input is the first one's 8-bit result).
// Saves sweep_cpu.aep (Software Only) and sweep_gpu.aep (CUDA), each with all frames in the render queue as TIFF with
// alpha: <frames>/cpu_[#####].tif, gpu_[#####].tif (<frames> = $FUCHIDORY_FRAMES_DIR, else <dir>). Writes <dir>/combos.txt (frame -> parameters). jsx.log ends with "done".
// Parameters are found by match name "YK Fuchidory-NNNN" (NNNN = the P_ index in src/host/fuchidory.h).
(function () {
    var outDir = $.getenv("FUCHIDORY_TEST_DIR");
    var framesDir = $.getenv("FUCHIDORY_FRAMES_DIR") || outDir;
    var logFile = new File(outDir + "/jsx.log");
    logFile.encoding = "UTF-8";
    function log(s) { logFile.open("a"); logFile.writeln(s); logFile.close(); }
    log("start");
    // P_ indices (src/host/fuchidory.h; FD_MAX_STOPS = 16, a stop is 6 params from P_STOP_FIRST = 28)
    var P = {
        position: 1, size: 2, distance: 3, blur: 4, overlap: 5, join: 6, miter: 7, aa: 8,
        fill: 10, color: 11, interp: 12, gshape: 13, loops: 15, loopOff: 16, loopSeam: 17, alongBase: 18, alongFit: 19,
        lineOrder: 20, acrossRepeat: 21, linAngle: 23, linWidth: 24, reverse: 25, stopCount: 27,
        trimOn: 127, trimStart: 128, trimEnd: 129, trimOff: 130, trimMulti: 131, trimOrder: 132, trimAngle: 133, trimDir: 134,
        cap: 135, capSquash: 136,
        dashOn: 139, dashLen: 140, dashGap: 141, dashOff: 142, dashFit: 143,
        polyOn: 146, polySimplify: 147, polyCorner: 148, polyDetail: 149, polyRough: 150, polyMotion: 151, polySpeed: 152,
        polyHold: 153, polySeed: 154,
        htOn: 157, htShape: 158, htCell: 159, htAngle: 160, htShapeRot: 161,
        thresh: 164, smooth: 165, compMode: 168, borderOp: 169, srcOp: 170
    };
    function stopP(k, f) { return 28 + k * 6 + f; } // f: 1 colour, 2 opacity, 3 location, 4 midpoint
    function pad4(n) { var s = String(n); while (s.length < 4) s = "0" + s; return s; }
    function param(fx, idx) {
        var p = fx.property("YK Fuchidory-" + pad4(idx));
        if (!p) throw new Error("no param YK Fuchidory-" + pad4(idx));
        return p;
    }
    // popups are 1-based (the menu's order in fuchidory.cpp), checkboxes 1/0, angles in degrees, colours [r, g, b] 0..1
    var combos = [
        {},
        { size: 0 },
        { size: 2 },
        { size: 200 },
        { size: 600, blur: 100 },
        { position: 2, join: 2, miter: 100 },
        { position: 3, join: 3, size: 6 },
        { distance: 40, size: 10 },
        { distance: -30, size: 20 },
        { overlap: 2, size: 30 },
        { aa: 0 },
        { fill: 2, gshape: 1, interp: 2 },
        { fill: 2, gshape: 2, loops: 3, loopOff: 25, loopSeam: 50, interp: 5 },
        { fill: 2, gshape: 2, alongBase: 2, alongFit: 1, reverse: 1 },
        { fill: 2, gshape: 2, alongBase: 3, lineOrder: 2, size: 24 },
        { fill: 2, gshape: 3, acrossRepeat: 4, interp: 6, size: 30 },
        { fill: 2, gshape: 4, linAngle: 30, linWidth: 200, interp: 4 },
        { fill: 2, gshape: 2, stopCount: 5, s1op: 0, s3op: 40 },
        { trimOn: 1, trimStart: 10, trimEnd: 70, cap: 2 },
        { trimOn: 1, trimStart: 5, trimEnd: 60, trimMulti: 2, trimOrder: 2, trimDir: 2, cap: 3, trimOff: 90 },
        { trimOn: 1, trimStart: 50, trimEnd: 50 },
        { trimOn: 1, trimStart: 0, trimEnd: 100, trimOff: 180, fill: 2, gshape: 2, alongBase: 4 },
        { trimOn: 1, trimStart: 20, trimEnd: 90, trimMulti: 2, trimOrder: 3, trimAngle: 135, capSquash: 2, cap: 2, size: 24 },
        { dashOn: 1, dashLen: 5, dashGap: 5 },
        { dashOn: 1, dashLen: 40, dashGap: 0, dashFit: 0, dashOff: 13 },
        { dashOn: 1, dashLen: 30, dashGap: 15, trimOn: 1, trimStart: 10, trimEnd: 80, cap: 2, size: 20 },
        { dashOn: 1, dashLen: 0.5, dashGap: 200, cap: 2, size: 20 },
        { polyOn: 1, polySimplify: 6, polyCorner: 45 },
        { polyOn: 1, polyRough: 20, polyMotion: 3, polyHold: 2, polySeed: 7 },
        { polyOn: 1, polySimplify: 80, polyDetail: 8, size: 30 },
        { htOn: 1, htCell: 10, size: 30 },
        { htOn: 1, htShape: 2, htCell: 3, htAngle: 0, size: 30 },
        { htOn: 1, htShape: 3, htCell: 60, htShapeRot: 30, size: 80 },
        { htOn: 1, htCell: 13.3, fill: 2, gshape: 2, trimOn: 1, trimStart: 0, trimEnd: 75, size: 24 },
        { thresh: 1 },
        { thresh: 99 },
        { smooth: 30 },
        { compMode: 2, borderOp: 50 },
        { compMode: 3, srcOp: 30, size: 20 },
        { blur: 200, size: 40 },
        { fill: 2, gshape: 2, loops: 2.8, dashOn: 1, dashLen: 25, dashGap: 10, trimOn: 1, trimStart: 5, trimEnd: 95,
          polyOn: 1, polyRough: 10, htOn: 1, htCell: 8, size: 60 }
    ];
    // after the held combinations: frames where time moves the result (polygonize smooth / boil, offsets keyed linearly)
    var MOVING = 30;
    var NF = combos.length + MOVING;
    try {
        app.beginSuppressDialogs();
        app.newProject();
        app.project.bitsPerChannel = 8;
        var comp = app.project.items.addComp("sweep", 1920, 1080, 1, NF / 24, 24);
        var dt = comp.frameDuration;
        function textLayer(str, size, pos) {
            var L = comp.layers.addText(str);
            var tp = L.property("ADBE Text Properties").property("ADBE Text Document");
            var td = tp.value;
            td.font = "TsukuGoPro-U"; td.fontSize = size; td.fillColor = [0.1, 0.1, 0.1]; td.applyFill = true;
            td.justification = ParagraphJustification.CENTER_JUSTIFY;
            tp.setValue(td);
            // centre the anchor on the text, then drift by 0.37 / 0.21 px a frame (never on the same pixel grid twice)
            var r = L.sourceRectAtTime(0, false);
            L.property("ADBE Transform Group").property("ADBE Anchor Point").setValue([r.left + r.width / 2, r.top + r.height / 2]);
            var ps = L.property("ADBE Transform Group").property("ADBE Position");
            ps.setValueAtTime(0, pos);
            ps.setValueAtTime((NF - 1) * dt, [pos[0] + 0.37 * (NF - 1), pos[1] + 0.21 * (NF - 1)]);
            return L;
        }
        // layer 1: the swept effect; text with holes, thin strokes, kana and latin
        var A = textLayer("やくるとごはん Fuchidory 8%", 150, [940, 400]);
        var fx = A.property("ADBE Effect Parade").addProperty("YK Fuchidory");
        // the effect's parameters as AE lists them (checked against P above)
        for (var i = 1; i <= fx.numProperties; i++) {
            var q = fx.property(i);
            if (i <= 12 || i >= 125) log("  param " + i + " " + q.matchName + " " + q.name);
        }
        var defaults = {};
        var used = {};
        for (var c = 0; c < combos.length; c++) for (var k in combos[c]) used[k] = true;
        for (var k2 in used) {
            if (k2 == "s1op" || k2 == "s3op") defaults[k2] = param(fx, stopP(k2 == "s1op" ? 1 : 3, 2)).value;
            else defaults[k2] = param(fx, P[k2]).value;
        }
        var lines = [];
        function setKey(prop, t, v, hold) {
            prop.setValueAtTime(t, v);
            if (hold) { var ki = prop.nearestKeyIndex(t); prop.setInterpolationTypeAtKey(ki, KeyframeInterpolationType.HOLD, KeyframeInterpolationType.HOLD); }
        }
        function propOf(k) { return k == "s1op" ? param(fx, stopP(1, 2)) : k == "s3op" ? param(fx, stopP(3, 2)) : param(fx, P[k]); }
        for (var f = 0; f < combos.length; f++) {
            var desc = [];
            for (var k3 in used) {
                var v = combos[f].hasOwnProperty(k3) ? combos[f][k3] : defaults[k3];
                setKey(propOf(k3), f * dt, v, true);
                if (combos[f].hasOwnProperty(k3)) desc.push(k3 + "=" + v);
            }
            lines.push(f + " " + (desc.length ? desc.join(" ") : "(defaults)"));
        }
        // the moving run: gradient along the line with its offset, dashes with their offset, polygonize smooth
        var m0 = combos.length;
        var moving = { fill: 2, gshape: 2, loops: 2, dashOn: 1, dashLen: 30, dashGap: 12, polyOn: 1, polyMotion: 2, polySpeed: 3, polyRough: 8, size: 24 };
        for (var k4 in used) setKey(propOf(k4), m0 * dt, moving.hasOwnProperty(k4) ? moving[k4] : defaults[k4], true);
        var lo = propOf("loopOff"), dof = propOf("dashOff");
        var LIN = KeyframeInterpolationType.LINEAR;
        lo.setValueAtTime(m0 * dt, 0); lo.setInterpolationTypeAtKey(lo.nearestKeyIndex(m0 * dt), KeyframeInterpolationType.HOLD, LIN);
        lo.setValueAtTime((NF - 1) * dt, 87);
        dof.setValueAtTime(m0 * dt, 0); dof.setInterpolationTypeAtKey(dof.nearestKeyIndex(m0 * dt), KeyframeInterpolationType.HOLD, LIN);
        dof.setValueAtTime((NF - 1) * dt, 151);
        for (var f2 = m0; f2 < NF; f2++) lines.push(f2 + " moving: gradient along (offset 0 -> 87), dashes 30/12 (offset 0 -> 151), polygonize smooth speed 3 rough 8, size 24");
        // layer 2: two Fuchidory stacked (a white border, then a halftone gradient on its result), as in the user's project
        var B = textLayer("縁取りFUCHIDORY", 120, [960, 820]);
        var b1 = B.property("ADBE Effect Parade").addProperty("YK Fuchidory");
        param(b1, P.size).setValue(7); param(b1, P.color).setValue([1, 1, 1, 1]);
        var b2 = B.property("ADBE Effect Parade").addProperty("YK Fuchidory");
        param(b2, P.size).setValue(17); param(b2, P.fill).setValue(2); param(b2, P.gshape).setValue(2);
        param(b2, P.htOn).setValue(1); param(b2, P.htCell).setValue(13.3); param(b2, P.blur).setValue(56);
        lines.push("layer 2 (all frames): two stacked: size 7 white; size 17 blur 56 gradient along + halftone cell 13.3");
        var cf = new File(outDir + "/combos.txt"); cf.encoding = "UTF-8"; cf.open("w"); cf.write(lines.join("\n") + "\n"); cf.close();
        var missing = [];
        try { var mf = app.fonts.missingOrSubstitutedFonts; for (var j = 0; j < mf.length; j++) missing.push(mf[j].postScriptName); } catch (e2) { missing.push("(app.fonts not available)"); }
        log("missing fonts: " + (missing.length ? missing.join(",") : "none"));
        if (missing.length) throw new Error("fonts missing in the test AE: " + missing.join(","));
        log("frames " + NF);
        var rq = app.project.renderQueue, tpl = null;
        var modes = [["cpu", GpuAccelType.SOFTWARE], ["gpu", GpuAccelType.CUDA]];
        for (var mi = 0; mi < modes.length; mi++) {
            while (rq.numItems > 0) rq.item(1).remove();
            app.project.gpuAccelType = modes[mi][1];
            var item = rq.items.add(comp);
            item.timeSpanStart = 0;
            item.timeSpanDuration = NF * dt;
            var om = item.outputModule(1);
            if (!tpl) {
                var all = om.templates;
                for (var t = 0; t < all.length; t++) if (/TIFF/i.test(all[t]) && /アルファ|Alpha/i.test(all[t])) tpl = all[t];
                log("output template: " + tpl);
            }
            om.applyTemplate(tpl);
            // (an uncompressed 1080p TIFF is 8 MB a frame and the build drive is small: the frames may go elsewhere,
            // FUCHIDORY_FRAMES_DIR. The output module's format and channels are read-only to scripts: no PNG)
            om.file = new File(framesDir + "/" + modes[mi][0] + "_[#####].tif");
            log(modes[mi][0] + " frames: " + om.file.fsName);
            app.project.save(new File(outDir + "/test_" + modes[mi][0] + ".aep"));
            log("saved test_" + modes[mi][0] + ".aep gpu " + app.project.gpuAccelType);
        }
        app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES);
        log("done");
    } catch (e) {
        log("EXCEPTION " + String(e.message) + " (line " + String(e.line) + ")");
        try { app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES); } catch (e3) {} // (else AE asks where to save on exit)
    }
})();
