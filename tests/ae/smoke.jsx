// Smoke test of the AE test harness (docs/13_ae_test_harness.md): Fuchidory loads, can be applied, and renders on the
// CPU and on the GPU (CUDA) in the hidden test AE.
// Writes into $FUCHIDORY_TEST_DIR: plain.png (the effect off: what AE draws itself), cpu.png (Software Only),
// gpu.png (CUDA), and jsx.log ending with "done". check_smoke.py judges them with plugin.log.
(function () {
    var outDir = $.getenv("FUCHIDORY_TEST_DIR");
    var logFile = new File(outDir + "/jsx.log");
    logFile.encoding = "UTF-8";
    function log(s) { logFile.open("a"); logFile.writeln(s); logFile.close(); }
    log("start");  // first line: a script that never runs writes nothing (DupliX harness 4.1)
    function png(comp, name) {
        var f = new File(outDir + "/" + name + ".png");
        if (f.exists) f.remove();
        comp.saveFrameToPng(0, f);
        for (var k = 0; k < 100 && !f.exists; k++) $.sleep(100);  // saveFrameToPng returns before the file is written
        $.sleep(300);
        log("png " + name + " exists=" + f.exists);
    }
    try {
        app.beginSuppressDialogs();
        app.newProject();
        app.project.bitsPerChannel = 8;  // a new project takes the last one's depth (DupliX 12/01)
        var comp = app.project.items.addComp("smoke", 400, 300, 1, 2, 30);
        var L = comp.layers.addSolid([1, 1, 1], "Target", 120, 80, 1);
        var fx = L.property("ADBE Effect Parade").addProperty("YK Fuchidory");
        log("effect " + (fx ? fx.matchName : "null") + " params=" + (fx ? fx.numProperties : 0));
        log("gpu choices: " + app.availableGPUAccelTypes.join(","));
        fx.enabled = false;
        png(comp, "plain");
        fx.enabled = true;
        app.project.gpuAccelType = GpuAccelType.SOFTWARE;
        app.purge(PurgeTarget.ALL_CACHES);
        png(comp, "cpu");
        app.project.gpuAccelType = GpuAccelType.CUDA;
        app.purge(PurgeTarget.ALL_CACHES);
        log("gpu set: " + app.project.gpuAccelType);
        png(comp, "gpu");
        app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES);  // a modified project would make AE ask where to save it
        log("done");
    } catch (e) {
        log("EXCEPTION " + String(e.message) + " (line " + String(e.line) + ")");
    }
})();
