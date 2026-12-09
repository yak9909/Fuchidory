// The test's project closed without saving, before AE is closed (11/30: a project left modified made AE ask where to
// save it when it was closed, and it was killed after 20 s). Writes step_done_close.txt into FUCHIDORY_TEST_DIR.
(function () {
    var outDir = $.getenv("FUCHIDORY_TEST_DIR");
    try {
        app.beginSuppressDialogs();
        app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES);
    } catch (e) {}
    var f = new File(outDir + "/step_done_close.txt");
    f.open("w"); f.writeln("ok"); f.close();
})();
