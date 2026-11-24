// ab_runner.js: plays raw/ab_input.wav through supervp.cross~ once per preset in ab_presets.txt and records
// each pass to raw/preset-<n>_external_raw.wav (4 channels: out L, out R, in1 L, in2 L).
// Runs inside Max's [js] object (classic js, ES5).
//
// Inlet 0:  "start", "stop", and the end-of-file bang from [sfplay~]
// Inlet 1:  replies from supervp.cross~'s info outlet (latency, ...)
// Outlet 0: messages to supervp.cross~
// Outlet 1: messages to [sfplay~ 4]
// Outlet 2: messages to [sfrecord~ 4]
// Outlet 3: progress messages to [print ab]

autowatch = 1;
inlets = 2;
outlets = 4;

var SETTLE_MS = 200;        // wait after parameter changes
var REINIT_MS = 1200;       // wait after window/transients changes (engine re-initialises)
var TAIL_MS = 400;          // keep recording after the input file ends (ab_render.py also pads the input)
var GAP_MS = 300;           // pause between presets

var presets = [];
var idx = -1;
var running = false;
var folder = "";
var lastWin = "";
var lastTr = -1;
var pending = null;
var logLines = [];

function schedule(ms, fn) {
    if (pending) { pending.cancel(); pending.freepeer(); }
    pending = new Task(fn, this);
    pending.schedule(ms);
}

function patcherFolder() {
    var p = this.patcher.filepath;
    if (!p) { return ""; }
    return p.substring(0, p.lastIndexOf("/") + 1);
}

function readPresets() {
    var f = new File(folder + "ab_presets.txt", "read");
    if (!f.isopen) { return false; }
    presets = [];
    while (f.position < f.eof) {
        var line = f.readline(4096);
        if (line === null) { break; }
        line = line.replace(/^\s+|\s+$/g, "");
        if (line.length === 0 || line.charAt(0) === "#") { continue; }
        var t = line.split(/\s+/);
        if (t.length < 12) { continue; }
        presets.push({
            n: t[0], X: +t[1], Y: +t[2], x: +t[3], y: +t[4], q: +t[5], e: +t[6],
            ps: +t[7], win: +t[8], fftover: +t[9], overlap: +t[10], tr: +t[11]
        });
    }
    f.close();
    return presets.length > 0;
}

function writeLog() {
    // raw/ab_log.txt: what supervp.cross~ itself reported per preset. ab_render.py reads it so that a
    // configuration the external silently refused (or handled differently) shows up in the report.
    var f = new File(folder + "raw/ab_log.txt", "write", "TEXT");
    if (!f.isopen) { post("ab: could not write raw/ab_log.txt\n"); return; }
    f.eof = 0;
    for (var i = 0; i < logLines.length; i++) { f.writeline(logLines[i]); }
    f.close();
}

function start() {
    if (inlet !== 0) { return; }
    folder = patcherFolder();
    if (folder === "") { post("ab: save this patch in the 'AB Tests' folder first\n"); return; }
    if (!readPresets()) {
        post("ab: cannot read " + folder + "ab_presets.txt\n");
        return;
    }
    post("ab: folder is " + folder + "\n");   // if recording fails, check this path for anything unexpected
    logLines = ["# preset reported-by-supervp.cross~"];
    idx = -1;
    lastWin = "";
    lastTr = -1;
    running = true;
    outlet(3, "starting", presets.length, "presets");
    schedule(500, nextPreset);
}

function stop() {
    if (inlet !== 0) { return; }
    running = false;
    if (pending) { pending.cancel(); }
    outlet(1, 0);
    outlet(2, 0);
    writeLog();
    outlet(3, "stopped");
}

function nextPreset() {
    if (!running) { return; }
    idx++;
    if (idx >= presets.length) { finish(); return; }
    var p = presets[idx];
    var win = p.win + " " + p.fftover + " " + p.overlap;
    var wait = SETTLE_MS;
    if (win !== lastWin) {
        outlet(0, "windowsize", p.win);
        outlet(0, "fftover", p.fftover);
        outlet(0, "oversamp", p.overlap);
        lastWin = win;
        wait = REINIT_MS;
    }
    // scaling order: amp left, freq left, amp right, freq right
    outlet(0, "scaling", p.X, p.Y, p.x, p.y);
    outlet(0, "qfactor", p.q);
    outlet(0, "qexp", p.e);
    outlet(0, "phasesync", p.ps);
    outlet(0, "transients", p.tr ? "on" : "off");
    if (p.tr !== lastTr) { lastTr = p.tr; wait = REINIT_MS; }   // toggling transients re-initialises the engine
    outlet(0, "reset");                                          // every preset starts from a clean engine
    schedule(wait, startPreset);
}

function startPreset() {
    if (!running) { return; }
    var p = presets[idx];
    outlet(3, "preset", p.n, "(" + (idx + 1) + " of " + presets.length + ")");
    outlet(0, "getlatency");
    outlet(0, "getwindowsize");
    outlet(0, "getfftover");
    outlet(0, "getoversamp");
    outlet(1, "open", folder + "raw/ab_input.wav");
    outlet(2, "samptype", "float32");
    outlet(2, "open", folder + "raw/preset-" + p.n + "_external_raw.wav");
    outlet(2, 1);   // start recording first, so the lead-in is positive (ab_render.py trims it)
    outlet(1, 1);   // then start playback
}

function bang() {
    // [sfplay~] reports the end of the input file
    if (inlet !== 0 || !running || idx < 0) { return; }
    schedule(TAIL_MS, stopPreset);
}

function stopPreset() {
    outlet(2, 0);   // stop recording, closes the file
    schedule(GAP_MS, nextPreset);
}

function finish() {
    running = false;
    writeLog();
    outlet(3, "done", presets.length, "presets - now run: ab_render.py collect");
}

function anything() {
    // replies from supervp.cross~ (inlet 1), e.g. "latency 1600"
    if (inlet !== 1) { return; }
    var a = arrayfromargs(arguments);
    var id = (idx >= 0 && idx < presets.length) ? presets[idx].n : "startup";
    logLines.push(id + " " + messagename + " " + a.join(" "));
    post("ab: svp " + messagename + " " + a.join(" ") + "\n");
}
