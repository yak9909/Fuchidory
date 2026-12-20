// tests/ae2probe: comps for the FD2Probe effects (probe.cpp). One comp per (layer kind, probe kind), 640x480 24 fps, 7 frames,
// one change per frame (hold keys):
//   0 nothing   1 move (+60, +30)   2 rotate 30   3 scale 150 %   4 parent (a null) rotated 20
//   5 camera moved +80 x (3D comps only)   6 camera Y rotation 20 (3D comps only)
// Env: FUCHIDORY_TEST_DIR (out, jsx.log), FDPROBE_ASSETS (F.png, F.pdf), FDPROBE_FRAMES (TIFFs), FDPROBE_STAGE
// (basic | upstream | item | param: the probe's "Try" popup), FDPROBE_SALT (a number put in the "Salt" slider: no disk-cache hits).
// Saves <out>/probe_<stage>.aep. jsx.log ends with "done".
(function () {
    var outDir = $.getenv("FUCHIDORY_TEST_DIR");
    var assets = $.getenv("FDPROBE_ASSETS");
    var framesDir = $.getenv("FDPROBE_FRAMES");
    var stage = $.getenv("FDPROBE_STAGE") || "basic";
    var salt = parseFloat($.getenv("FDPROBE_SALT") || "0");
    var logFile = new File(outDir + "/jsx.log"); logFile.encoding = "UTF-8";
    function log(s) { logFile.open("a"); logFile.writeln(s); logFile.close(); }
    log("start stage=" + stage);
    // fxmask: as override, and the 2D shape / text / pdf_on layers get a mask (the upper 60 % of their bounds) and, before
    // the probe, Simple Choker at -5 (the matte grows by 5 px): does the layer-space image include them?
    var TRY = { basic: 1, npv0: 1, upstream: 2, item: 3, param: 4, override: 5, fxmask: 5 }[stage];  // npv0: as basic, "Non-param vary" off
    var F = [[50, 20], [150, 20], [150, 50], [80, 50], [80, 85], [130, 85], [130, 115], [80, 115], [80, 180], [50, 180]];
    var NF = 7, W = 640, H = 480, FPS = 24, dt = 1 / FPS, HOLD = KeyframeInterpolationType.HOLD;
    function holdKeys(prop, vals) { // vals[f] for f = 0..NF-1
        for (var f = 0; f < NF; f++) prop.setValueAtTime(f * dt, vals[f]);
        for (var k = 1; k <= prop.numKeys; k++) prop.setInterpolationTypeAtKey(k, HOLD, HOLD);
    }
    function add(a, b) { var r = []; for (var i = 0; i < a.length; i++) r.push(a[i] + (b[i] || 0)); return r; }  // 2D positions come as [x, y, 0]
    function shapeF(comp) {
        var S = comp.layers.addShape();
        var grp = S.property("ADBE Root Vectors Group").addProperty("ADBE Vector Group");
        var path = grp.property("ADBE Vectors Group").addProperty("ADBE Vector Shape - Group");
        var sh = new Shape(); var v = []; for (var i = 0; i < F.length; i++) v.push([F[i][0] - 100, F[i][1] - 100]);
        sh.vertices = v; sh.closed = true; path.property("ADBE Vector Shape").setValue(sh);
        grp.property("ADBE Vectors Group").addProperty("ADBE Vector Graphic - Fill").property("ADBE Vector Fill Color").setValue([0.3, 0.8, 0.3]);
        S.property("ADBE Transform Group").property("ADBE Position").setValue([comp.width / 2, comp.height / 2]);
        return S;
    }
    var items = {};
    function footage(name) {
        if (!items[name]) items[name] = app.project.importFile(new ImportOptions(new File(assets + "/" + name)));
        return items[name];
    }
    var pre = null;
    function precomp() {
        if (!pre) { pre = app.project.items.addComp("pre_F", 400, 400, 1, NF / FPS, FPS); shapeF(pre); }
        return pre;
    }
    // kind -> function(comp) returning the probed layer
    var kinds = [
        ["shape", false, function (c) { return shapeF(c); }],
        ["text", false, function (c) {
            var T = c.layers.addText("F"); var tp = T.property("ADBE Text Properties").property("ADBE Text Document"); var td = tp.value;
            td.font = "ArialMT"; td.fontSize = 200; td.fillColor = [0.9, 0.2, 0.6]; td.applyFill = true; tp.setValue(td);
            var r = T.sourceRectAtTime(0, false);
            T.property("ADBE Transform Group").property("ADBE Anchor Point").setValue([r.left + r.width / 2, r.top + r.height / 2]);
            T.property("ADBE Transform Group").property("ADBE Position").setValue([c.width / 2, c.height / 2]);
            return T; }],
        ["solid", false, function (c) { return c.layers.addSolid([0.8, 0.8, 0.2], "solid", 160, 60, 1); }],
        ["png", false, function (c) { return c.layers.add(footage("F.png")); }],
        ["pdf_off", false, function (c) { return c.layers.add(footage("F.pdf")); }],
        ["pdf_on", false, function (c) { var L = c.layers.add(footage("F.pdf")); L.collapseTransformation = true; return L; }],
        ["pre_off", false, function (c) { return c.layers.add(precomp()); }],
        ["pre_on", false, function (c) { var L = c.layers.add(precomp()); L.collapseTransformation = true; return L; }],
        ["shape3d", true, function (c) { return shapeF(c); }],
        ["png3d", true, function (c) { return c.layers.add(footage("F.png")); }],
        ["pdf3d_on", true, function (c) { var L = c.layers.add(footage("F.pdf")); L.collapseTransformation = true; return L; }],
        ["pre3d_on", true, function (c) { var L = c.layers.add(precomp()); L.collapseTransformation = true; return L; }]
    ];
    var probes = [["S", "YK FD2Probe Smart"], ["L", "YK FD2Probe Legacy"]];
    try {
        app.beginSuppressDialogs();
        app.newProject();
        app.project.bitsPerChannel = 8;
        app.project.gpuAccelType = GpuAccelType.SOFTWARE;
        var rq = app.project.renderQueue, tpl = null, comps = [];
        for (var ki = 0; ki < kinds.length; ki++) for (var pi = 0; pi < probes.length; pi++) {
            var name = kinds[ki][0] + "_" + probes[pi][0], is3d = kinds[ki][1];
            var c = app.project.items.addComp(name, W, H, 1, NF / FPS, FPS);
            var L = kinds[ki][2](c);
            L.property("ADBE Transform Group").property("ADBE Position").setValue([W / 2, H / 2]);
            if (is3d) L.threeDLayer = true;
            var nul = c.layers.addNull(); nul.name = "P";
            nul.property("ADBE Transform Group").property("ADBE Position").setValue([W / 2, H / 2]);
            if (is3d) nul.threeDLayer = true;
            L.parent = nul;
            var tg = L.property("ADBE Transform Group");
            var pos = tg.property("ADBE Position"), p0 = pos.value;
            var mv = is3d ? [60, 30, 0] : [60, 30];
            holdKeys(pos, [p0, add(p0, mv), p0, p0, p0, p0, p0]);
            var rot = tg.property(is3d ? "ADBE Rotate Z" : "ADBE Rotate Z");
            holdKeys(rot, [0, 0, 30, 0, 0, 0, 0]);
            var sc = tg.property("ADBE Scale"), s0 = sc.value, s1 = is3d ? [150, 150, 150] : [150, 150];
            holdKeys(sc, [s0, s0, s0, s1, s0, s0, s0]);
            holdKeys(nul.property("ADBE Transform Group").property("ADBE Rotate Z"), [0, 0, 0, 0, 20, 0, 0]);
            if (is3d) {
                var cam = c.layers.addCamera("Cam", [W / 2, H / 2]);
                var cp = cam.property("ADBE Transform Group").property("ADBE Position"), c0 = cp.value;
                holdKeys(cp, [c0, c0, c0, c0, c0, add(c0, [80, 0, 0]), c0]);
                holdKeys(cam.property("ADBE Transform Group").property("ADBE Rotate Y"), [0, 0, 0, 0, 0, 0, 20]);
            }
            if (stage === "fxmask" && (kinds[ki][0] === "shape" || kinds[ki][0] === "text" || kinds[ki][0] === "pdf_on")) {
                var r0 = L.sourceRectAtTime(0, false);
                var mk = L.property("ADBE Mask Parade").addProperty("ADBE Mask Atom");
                var ms = new Shape(), mb = r0.top + r0.height * 0.6;
                ms.vertices = [[r0.left - 20, r0.top - 20], [r0.left + r0.width + 20, r0.top - 20], [r0.left + r0.width + 20, mb], [r0.left - 20, mb]];
                ms.closed = true; mk.property("ADBE Mask Shape").setValue(ms);
                var ch = L.property("ADBE Effect Parade").addProperty("ADBE Simple Choker");
                ch.property(2).setValue(-5);
                log(name + ": mask y < " + mb + " (layer), Simple Choker -5 before the probe");
            }
            var fx = L.property("ADBE Effect Parade").addProperty(probes[pi][1]);
            fx.property(probes[pi][1] + "-0002").setValue(TRY);
            fx.property(probes[pi][1] + "-0006").setValue(salt);
            if (stage === "npv0") fx.property(probes[pi][1] + "-0005").setValue(0);
            if (TRY === 4) {
                try { fx.property(probes[pi][1] + "-0001").setValue(L.index); log(name + ": layer param -> itself (" + L.index + ")"); }
                catch (e4) { log(name + ": layer param -> itself refused: " + e4.message); }
            }
            comps.push([c, name + (is3d ? " 3d" : "")]);
        }
        // render queue last, all in one go (the template name read from AE garbles after other work: docs/13 4.1)
        var names = [];
        for (var ci = 0; ci < comps.length; ci++) {
            var item = rq.items.add(comps[ci][0]); item.timeSpanStart = 0; item.timeSpanDuration = NF * dt;
            var om = item.outputModule(1);
            if (!tpl) { var all = om.templates; for (var t = 0; t < all.length; t++) if (/TIFF/i.test(all[t]) && /アルファ|Alpha/i.test(all[t])) tpl = all[t]; log("output template: " + tpl); }
            om.applyTemplate(tpl);
            om.file = new File(framesDir + "/" + stage + "/" + comps[ci][0].name + "_[###].tif");
            names.push(comps[ci][1]);
        }
        log("comps " + names.join(", "));
        var miss = []; try { var mf = app.fonts.missingOrSubstitutedFonts; for (var m = 0; m < mf.length; m++) miss.push(mf[m].postScriptName); } catch (e2) {}
        log("missing fonts: " + (miss.length ? miss.join(",") : "none"));
        app.project.save(new File(outDir + "/probe_" + stage + ".aep"));
        log("saved probe_" + stage + ".aep");
        app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES);
        log("done");
    } catch (e) {
        log("EXCEPTION " + String(e.message) + " (line " + String(e.line) + ")");
        try { app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES); } catch (e3) {}
    }
})();
