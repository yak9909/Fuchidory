// tests/ae2layer: Fuchidory2 on layers that move, turn, scale and are seen by a camera (the border is drawn from the layer's
// picture before its transform). One comp per case, 640x480 24 fps, NF frames; size 12, round caps, trim end 40 %.
// Env: FUCHIDORY_TEST_DIR (out), FD2L_ASSETS (F.png, F.pdf), FD2L_FRAMES (TIFFs). Saves layer.aep, cases.txt ("name first
// frames", in the render order). jsx.log ends with "done".
(function () {
    var outDir = $.getenv("FUCHIDORY_TEST_DIR"), assets = $.getenv("FD2L_ASSETS"), framesDir = $.getenv("FD2L_FRAMES");
    var logFile = new File(outDir + "/jsx.log"); logFile.encoding = "UTF-8";
    function log(s) { logFile.open("a"); logFile.writeln(s); logFile.close(); }
    log("start");
    var NF = 11, W = 640, H = 480, FPS = 24, dt = 1 / FPS, LIN = KeyframeInterpolationType.LINEAR, FX = "YK Fuchidory2";
    var F = [[50, 20], [150, 20], [150, 50], [80, 50], [80, 85], [130, 85], [130, 115], [80, 115], [80, 180], [50, 180]];
    function lin(p, a, b, t0) { t0 = t0 || 0; p.setValueAtTime(t0, a); p.setValueAtTime(t0 + (NF - 1) * dt, b); for (var k = 1; k <= p.numKeys; k++) p.setInterpolationTypeAtKey(k, LIN, LIN); }
    function tr(L, n) { return L.property("ADBE Transform Group").property(n); }
    function shape(c) {
        var S = c.layers.addShape(), g = S.property("ADBE Root Vectors Group").addProperty("ADBE Vector Group"), v = g.property("ADBE Vectors Group");
        var sh = new Shape(), q = []; for (var i = 0; i < F.length; i++) q.push([F[i][0] - 100, F[i][1] - 100]); sh.vertices = q; sh.closed = true;
        v.addProperty("ADBE Vector Shape - Group").property("ADBE Vector Shape").setValue(sh);
        var el = v.addProperty("ADBE Vector Shape - Ellipse"); el.property("ADBE Vector Ellipse Size").setValue([50, 80]); el.property("ADBE Vector Ellipse Position").setValue([95, 40]);
        v.addProperty("ADBE Vector Graphic - Fill").property("ADBE Vector Fill Color").setValue([0.1, 0.3, 0.8]);
        return S;
    }
    function text(c) {
        var T = c.layers.addText("S8g"), tp = T.property("ADBE Text Properties").property("ADBE Text Document"), td = tp.value;
        td.font = "ArialMT"; td.fontSize = 150; td.fillColor = [0.7, 0.1, 0.4]; td.applyFill = true; tp.setValue(td);
        var r = T.sourceRectAtTime(0, false); tr(T, "ADBE Anchor Point").setValue([r.left + r.width / 2, r.top + r.height / 2]); return T;
    }
    var items = {}; function footage(n) { if (!items[n]) items[n] = app.project.importFile(new ImportOptions(new File(assets + "/" + n))); return items[n]; }
    function pdf(c) { var L = c.layers.add(footage("F.pdf")); L.collapseTransformation = true; return L; }
    var pre = null; function precomp(c) { if (!pre) { pre = app.project.items.addComp("pre", 400, 400, 1, 10, FPS); shape(pre); } var L = c.layers.add(pre); L.collapseTransformation = true; return L; }
    function rot(L) { lin(tr(L, "ADBE Rotate Z"), 0, 40); }
    function scl(L) { lin(tr(L, "ADBE Scale"), [100, 100], [230, 230]); }
    function mov(L) { lin(tr(L, "ADBE Position"), [313, 236], [316.7, 238.1]); }
    function cam(c) { var C = c.layers.addCamera("Cam", [W / 2, H / 2]), p = C.property("ADBE Transform Group").property("ADBE Position"), z = 888.889;
        for (var f = 0; f < NF; f++) { var a = f * 5 * Math.PI / 180; p.setValueAtTime(f * dt, [W / 2 + Math.sin(a) * z, H / 2, -Math.cos(a) * z]); } }
    var cases = [
        ["shape_move", shape, mov], ["shape_rot", shape, rot], ["shape_scale", shape, scl], ["text_move", text, mov], ["text_rot", text, rot], ["text_scale", text, scl],
        ["pdf_rot", pdf, rot],
        ["text_mirror", text, function (L) { tr(L, "ADBE Scale").setValue([-120, 80]); rot(L); }],
        ["text_parent", text, function (L, c) { var n = c.layers.addNull(); tr(n, "ADBE Position").setValue([300, 200]); L.parent = n; rot(n); }],
        ["text_outside", text, function (L) { lin(tr(L, "ADBE Position"), [320, 240], [-60, 240]); }],
        ["shape_time", shape, function (L) {   // starts 0.5 s before the comp, stretched to 200 %: the ellipse grows (keys in layer time)
            L.startTime = -0.5; L.stretch = 200; L.startTime = -0.5; L.outPoint = 5; rot(L);
            var s = L.property("ADBE Root Vectors Group").property(1).property("ADBE Vectors Group").property(2).property("ADBE Vector Ellipse Size"); lin(s, [20, 30], [70, 110]); }],
        ["text_blur", text, function (L, c) { L.motionBlur = true; c.motionBlur = true; lin(tr(L, "ADBE Position"), [200, 240], [440, 240]); }],
        ["shape_fxbefore", shape, function (L) { L.property("ADBE Effect Parade").addProperty("ADBE Simple Choker").property(2).setValue(-5); scl(L); }],
        ["shape_fxoff", shape, function (L) { var e = L.property("ADBE Effect Parade").addProperty("ADBE Simple Choker"); e.property(2).setValue(-5); e.enabled = false; scl(L); }],
        ["shape_mask", shape, function (L) { var m = L.property("ADBE Mask Parade").addProperty("ADBE Mask Atom"), s = new Shape(); s.vertices = [[-80, -100], [140, -100], [140, 40], [-80, 40]]; s.closed = true; m.property("ADBE Mask Shape").setValue(s); rot(L); }],
        ["pre_on", precomp, rot],
        ["shape_twice", shape, function (L) { rot(L); L.property("ADBE Effect Parade").addProperty(FX).property(FX + "-0006").setValue(8); }],
        ["shape3d_cam", shape, function (L, c) { L.threeDLayer = true; cam(c); }],
        ["text3d_cam", text, function (L, c) { L.threeDLayer = true; cam(c); }],
        ["text3d_nocam", text, function (L) { L.threeDLayer = true; lin(tr(L, "ADBE Rotate Y"), 0, 60); }],
        ["text3d_scale", text, function (L, c) { L.threeDLayer = true; cam(c); tr(L, "ADBE Scale").setValue([170, 170, 170]); }],
        ["pdf3d_cam", pdf, function (L, c) { L.threeDLayer = true; cam(c); }],
        ["mask3d_cam", shape, function (L, c) { L.threeDLayer = true; cam(c); var m = L.property("ADBE Mask Parade").addProperty("ADBE Mask Atom"), s = new Shape(); s.vertices = [[-80, -100], [140, -100], [140, 40], [-80, 40]]; s.closed = true; m.property("ADBE Mask Shape").setValue(s); }],
        ["text_half", text, rot], ["shape3d_half", shape, function (L, c) { L.threeDLayer = true; cam(c); }]
    ];
    var only = $.getenv("FD2L_CASES");
    try {
        app.beginSuppressDialogs(); app.newProject(); app.project.bitsPerChannel = parseInt($.getenv("FD2L_BPC") || "8", 10); app.project.gpuAccelType = GpuAccelType.SOFTWARE;
        var made = [];
        for (var i = 0; i < cases.length; i++) {
            if (only && ("," + only + ",").indexOf("," + cases[i][0] + ",") < 0) continue;
            var c = app.project.items.addComp(cases[i][0], W, H, 1, NF / FPS, FPS), L = cases[i][1](c);
            tr(L, "ADBE Position").setValue([W / 2, H / 2]); cases[i][2](L, c);
            var e = L.property("ADBE Effect Parade").addProperty(FX);
            e.property(FX + "-0006").setValue(12); e.property(FX + "-0013").setValue([1, 0.75, 0.1]); e.property(FX + "-0023").setValue(1); e.property(FX + "-0025").setValue(40); e.property(FX + "-0039").setValue(2);
            made.push(c);
        }
        var rq = app.project.renderQueue, tpl = null, lines = [];
        for (var j = 0; j < made.length; j++) {
            var it = rq.items.add(made[j]); it.timeSpanStart = 0; it.timeSpanDuration = NF * dt;
            if (/_half$/.test(made[j].name)) it.setSettings({ "Resolution": "Half" });
            var om = it.outputModule(1);
            if (!tpl) { var all = om.templates; for (var t = 0; t < all.length; t++) if (/TIFF/i.test(all[t]) && /アルファ|Alpha/i.test(all[t])) tpl = all[t]; }
            om.applyTemplate(tpl); om.file = new File(framesDir + "/" + made[j].name + "_[###].tif"); lines.push(made[j].name + " " + NF);
        }
        var cf = new File(outDir + "/cases.txt"); cf.open("w"); cf.write(lines.join("\n") + "\n"); cf.close();
        app.project.save(new File(outDir + "/layer.aep")); app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES); log("done");
    } catch (ex) { log("EXCEPTION " + String(ex.message) + " (line " + String(ex.line) + ")"); try { app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES); } catch (e3) {} }
})();
