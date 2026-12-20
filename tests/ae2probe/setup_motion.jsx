// tests/ae2probe: continuous motion for the jitter test (tools/fd2lab/xform_jitter.py). FD2Probe Smart only, "Try" =
// override (layer-space image). 640x480 24 fps, 41 frames (0..40), linear keys:
//   *_move   position +0.37, +0.21 px a frame (as test9)     *_rot  rotation 0.5 deg a frame     *_scale  100 -> 150 %
//   shape3d_orbit  a 3D shape, the camera orbits 1 deg a frame around the comp centre
// Shapes: "shape" = the F polygon and an ellipse (curves) in one shape layer; "text" = "S8g" in Arial (curves).
// Env as setup.jsx: FUCHIDORY_TEST_DIR, FDPROBE_FRAMES, FDPROBE_SALT. Saves probe_motion.aep. jsx.log ends with "done".
(function () {
    var outDir = $.getenv("FUCHIDORY_TEST_DIR");
    var framesDir = $.getenv("FDPROBE_FRAMES");
    var salt = parseFloat($.getenv("FDPROBE_SALT") || "0");
    var logFile = new File(outDir + "/jsx.log"); logFile.encoding = "UTF-8";
    function log(s) { logFile.open("a"); logFile.writeln(s); logFile.close(); }
    log("start motion");
    var F = [[50, 20], [150, 20], [150, 50], [80, 50], [80, 85], [130, 85], [130, 115], [80, 115], [80, 180], [50, 180]];
    var NF = 41, W = 640, H = 480, FPS = 24, dt = 1 / FPS, LIN = KeyframeInterpolationType.LINEAR, PROBE = "YK FD2Probe Smart";
    function lin(prop, v0, v1) {
        prop.setValueAtTime(0, v0); prop.setValueAtTime((NF - 1) * dt, v1);
        for (var k = 1; k <= prop.numKeys; k++) prop.setInterpolationTypeAtKey(k, LIN, LIN);
    }
    function shapeLayer(c) {
        var S = c.layers.addShape();
        var root = S.property("ADBE Root Vectors Group");
        var g = root.addProperty("ADBE Vector Group");
        var path = g.property("ADBE Vectors Group").addProperty("ADBE Vector Shape - Group");
        var sh = new Shape(); var v = []; for (var i = 0; i < F.length; i++) v.push([F[i][0] - 100, F[i][1] - 100]);
        sh.vertices = v; sh.closed = true; path.property("ADBE Vector Shape").setValue(sh);
        var el = g.property("ADBE Vectors Group").addProperty("ADBE Vector Shape - Ellipse");
        el.property("ADBE Vector Ellipse Size").setValue([70, 110]); el.property("ADBE Vector Ellipse Position").setValue([95, 10]);
        g.property("ADBE Vectors Group").addProperty("ADBE Vector Graphic - Fill").property("ADBE Vector Fill Color").setValue([0.3, 0.8, 0.3]);
        return S;
    }
    function textLayerInt(c) {   // anchor on whole pixels, so whole-pixel positions give whole-pixel moves
        var T = textLayer(c), ap = T.property("ADBE Transform Group").property("ADBE Anchor Point"), v = ap.value;
        ap.setValue([Math.round(v[0]), Math.round(v[1])]);
        return T;
    }
    function textLayer(c) {
        var T = c.layers.addText("S8g"); var tp = T.property("ADBE Text Properties").property("ADBE Text Document"); var td = tp.value;
        td.font = "ArialMT"; td.fontSize = 150; td.fillColor = [0.9, 0.2, 0.6]; td.applyFill = true; tp.setValue(td);
        var r = T.sourceRectAtTime(0, false);
        T.property("ADBE Transform Group").property("ADBE Anchor Point").setValue([r.left + r.width / 2, r.top + r.height / 2]);
        return T;
    }
    var cases = [
        ["shape_move", shapeLayer, "move"], ["shape_rot", shapeLayer, "rot"], ["shape_scale", shapeLayer, "scale"],
        ["text_move", textLayer, "move"], ["text_rot", textLayer, "rot"], ["text_scale", textLayer, "scale"],
        ["shape3d_orbit", shapeLayer, "orbit"],
        ["text_int", textLayerInt, "quarter"]   // +0.25 px a frame in x and y: frames 0, 4, 8, ... are whole-pixel moves
    ];
    var only = $.getenv("FDPROBE_CASES");   // optional: comma-separated case names to build
    if (only) {
        var keep = [], names = "," + only + ",";
        for (var q = 0; q < cases.length; q++) if (names.indexOf("," + cases[q][0] + ",") >= 0) keep.push(cases[q]);
        cases = keep;
    } else {
        cases.pop();   // the default set stays as it was
    }
    try {
        app.beginSuppressDialogs();
        app.newProject();
        app.project.bitsPerChannel = 8;
        app.project.gpuAccelType = GpuAccelType.SOFTWARE;
        var comps = [];
        for (var ci = 0; ci < cases.length; ci++) {
            var c = app.project.items.addComp(cases[ci][0], W, H, 1, NF / FPS, FPS);
            var L = cases[ci][1](c), tg = L.property("ADBE Transform Group"), m = cases[ci][2];
            tg.property("ADBE Position").setValue([W / 2, H / 2]);
            if (m === "move") lin(tg.property("ADBE Position"), [W / 2 - 7, H / 2 - 4], [W / 2 - 7 + 0.37 * (NF - 1), H / 2 - 4 + 0.21 * (NF - 1)]);
            if (m === "quarter") lin(tg.property("ADBE Position"), [W / 2 - 7, H / 2 - 4], [W / 2 - 7 + 0.25 * (NF - 1), H / 2 - 4 + 0.25 * (NF - 1)]);
            if (m === "rot") lin(tg.property("ADBE Rotate Z"), 0, 0.5 * (NF - 1));
            if (m === "scale") lin(tg.property("ADBE Scale"), [100, 100], [150, 150]);
            if (m === "orbit") {
                L.threeDLayer = true;
                var cam = c.layers.addCamera("Cam", [W / 2, H / 2]);
                var cp = cam.property("ADBE Transform Group").property("ADBE Position"), z = -888.889;
                for (var f = 0; f < NF; f++) {   // circle of radius |z| around the comp centre in the x-z plane, 1 deg a frame
                    var a = f * Math.PI / 180; cp.setValueAtTime(f * dt, [W / 2 + Math.sin(a) * -z, H / 2, Math.cos(a) * z]);
                }            }
            var fx = L.property("ADBE Effect Parade").addProperty(PROBE);
            fx.property(PROBE + "-0002").setValue(5);
            fx.property(PROBE + "-0006").setValue(salt);
            comps.push(c);
        }
        var rq = app.project.renderQueue, tpl = null;
        for (var i2 = 0; i2 < comps.length; i2++) {
            var item = rq.items.add(comps[i2]); item.timeSpanStart = 0; item.timeSpanDuration = NF * dt;
            var om = item.outputModule(1);
            if (!tpl) { var all = om.templates; for (var t = 0; t < all.length; t++) if (/TIFF/i.test(all[t]) && /アルファ|Alpha/i.test(all[t])) tpl = all[t]; log("output template: " + tpl); }
            om.applyTemplate(tpl);
            om.file = new File(framesDir + "/motion/" + comps[i2].name + "_[###].tif");
        }
        var miss = []; try { var mf = app.fonts.missingOrSubstitutedFonts; for (var mm = 0; mm < mf.length; mm++) miss.push(mf[mm].postScriptName); } catch (e2) {}
        log("missing fonts: " + (miss.length ? miss.join(",") : "none"));
        app.project.save(new File(outDir + "/probe_motion.aep"));
        log("saved probe_motion.aep");
        app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES);
        log("done");
    } catch (e) {
        log("EXCEPTION " + String(e.message) + " (line " + String(e.line) + ")");
        try { app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES); } catch (e3) {}
    }
})();
