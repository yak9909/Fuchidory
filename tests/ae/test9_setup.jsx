// The user's test project (a copy: $FUCHIDORY_USER_AEP; never the user's file) made into two projects for aerender:
// test_cpu.aep (Software Only) and test_gpu.aep (CUDA), each with frames 0..8 of the comp that has Fuchidory in its
// render queue as TIFF with alpha: <dir>/cpu_[#####].tif and <dir>/gpu_[#####].tif. run_test9.ps1 then renders them.
// Logs the comps, layers and effects, and the fonts AE is missing (the test AE starts with few fonts:
// FUCHIDORY_AE_FONTS must name the fonts of the text layers). jsx.log ends with "done".
(function () {
    var outDir = $.getenv("FUCHIDORY_TEST_DIR");
    var logFile = new File(outDir + "/jsx.log");
    logFile.encoding = "UTF-8";
    function log(s) { logFile.open("a"); logFile.writeln(s); logFile.close(); }
    log("start");
    try {
        app.beginSuppressDialogs();
        app.open(new File($.getenv("FUCHIDORY_USER_AEP")));
        var target = null;
        for (var i = 1; i <= app.project.numItems; i++) {
            var it = app.project.item(i);
            if (!(it instanceof CompItem)) continue;
            log("comp " + i + ": " + it.name + " " + it.width + "x" + it.height + " fps " + it.frameRate + " layers " + it.numLayers);
            for (var j = 1; j <= it.numLayers; j++) {
                var ly = it.layer(j), fxs = ly.property("ADBE Effect Parade"), names = [];
                if (fxs) for (var k = 1; k <= fxs.numProperties; k++) {
                    names.push(fxs.property(k).matchName);
                    if (fxs.property(k).matchName == "YK Fuchidory" && !target) target = it;
                }
                var font = "";
                try { if (ly instanceof TextLayer) font = " font " + ly.property("ADBE Text Properties").property("ADBE Text Document").value.font; } catch (e1) {}
                log("  layer " + j + ": " + ly.name + font + " [" + names.join(",") + "]");
                // the layer's transform at frames 0 and 1 (P-04: the matrix the effect reads must be layer -> comp)
                var tg = ly.property("ADBE Transform Group");
                for (var fr = 0; fr < 2; fr++) {
                    var tt = fr * it.frameDuration;
                    log("    xform t " + tt.toFixed(4) + " pos " + tg.property("ADBE Position").valueAtTime(tt, false).join(",") +
                        " anchor " + tg.property("ADBE Anchor Point").valueAtTime(tt, false).join(",") +
                        " scale " + tg.property("ADBE Scale").valueAtTime(tt, false).join(",") +
                        " rot " + tg.property("ADBE Rotate Z").valueAtTime(tt, false));
                }
            }
        }
        var missing = [];
        try { var m = app.fonts.missingOrSubstitutedFonts; for (var f = 0; f < m.length; f++) missing.push(m[f].postScriptName); } catch (e2) { missing.push("(app.fonts not available)"); }
        log("missing fonts: " + (missing.length ? missing.join(",") : "none"));
        // a project saved while a font is missing would render other letters: stop (FUCHIDORY_AE_FONTS lacks it)
        if (missing.length) throw new Error("fonts missing in the test AE: " + missing.join(",") + " (run_test9.ps1 -Fonts)");
        if (!target) throw new Error("no comp with Fuchidory");
        log("target " + target.name + " bpc " + app.project.bitsPerChannel);
        var rq = app.project.renderQueue;
        // template names once (DupliX 4.1: later lookups came back garbled)
        var tpl = null;
        var modes = [["cpu", GpuAccelType.SOFTWARE], ["gpu", GpuAccelType.CUDA]];
        for (var mi = 0; mi < modes.length; mi++) {
            while (rq.numItems > 0) rq.item(1).remove();
            app.project.gpuAccelType = modes[mi][1];
            var item = rq.items.add(target);
            item.timeSpanStart = 0;
            item.timeSpanDuration = 9 * target.frameDuration;
            var om = item.outputModule(1);
            if (!tpl) {
                var all = om.templates;
                for (var t = 0; t < all.length; t++) if (/TIFF/i.test(all[t]) && /アルファ|Alpha/i.test(all[t])) tpl = all[t];
                if (!tpl) for (var t2 = 0; t2 < all.length; t2++) if (/TIFF/i.test(all[t2])) tpl = all[t2];
                log("output template: " + tpl);
            }
            om.applyTemplate(tpl);
            om.file = new File(outDir + "/" + modes[mi][0] + "_[#####].tif");
            app.project.save(new File(outDir + "/test_" + modes[mi][0] + ".aep"));
            log("saved test_" + modes[mi][0] + ".aep gpu " + app.project.gpuAccelType);
        }
        app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES);
        log("done");
    } catch (e) {
        log("EXCEPTION " + String(e.message) + " (line " + String(e.line) + ")");
    }
})();
