// harness_runner.js: steps supervp.cross~ through every case in cases.txt and records each one.
// Runs inside Max's [js] object (classic js, ES5).
//
// Inlet 0:  "start", "stop", and the end-of-file bang from [sfplay~]
// Inlet 1:  replies from supervp.cross~'s info outlet (latency, transients, ...)
// Outlet 0: messages to supervp.cross~
// Outlet 1: messages to [sfplay~ 2]
// Outlet 2: messages to [sfrecord~ 4]
// Outlet 3: progress messages to [print harness]

autowatch = 1;
inlets = 2;
outlets = 4;

var SETTLE_MS = 200;        // wait after parameter changes
var REINIT_MS = 1200;       // wait after window changes (engine re-initialises)
var TAIL_MS = 600;          // keep recording after the stimulus ends
var GAP_MS = 300;           // pause between cases

var cases = [];
var idx = -1;
var running = false;
var folder = "";
var lastWin = "";
var lastTr = -1;
var logLines = [];
var pending = null;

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

function log(s) {
    logLines.push(s);
}

function readCases() {
    var f = new File(folder + "cases.txt", "read");
    if (!f.isopen) { return false; }
    cases = [];
    while (f.position < f.eof) {
        var line = f.readline(4096);
        if (line === null) { break; }
        line = line.replace(/^\s+|\s+$/g, "");
        if (line.length === 0 || line.charAt(0) === "#") { continue; }
        var t = line.split(/\s+/);
        cases.push({
            id: t[0], stim: t[1], win: +t[2], fftover: +t[3], overlap: +t[4],
            X: +t[5], Y: +t[6], x: +t[7], y: +t[8], q: +t[9], e: +t[10],
            ps: +t[11], tr: +t[12]
        });
    }
    f.close();
    return true;
}

function writeLog() {
    var f = new File(folder + "renders/harness_log.txt", "write", "TEXT");
    if (!f.isopen) { post("harness: could not write renders/harness_log.txt\n"); return; }
    f.position = f.eof;   // append, so earlier rounds' replies are kept
    for (var i = 0; i < logLines.length; i++) { f.writeline(logLines[i]); }
    f.close();
}

function start() {
    if (inlet !== 0) { return; }
    folder = patcherFolder();
    if (folder === "") { post("harness: save the patcher next to cases.txt first\n"); return; }
    if (!readCases()) { post("harness: cannot read " + folder + "cases.txt (run generate_stimuli.py)\n"); return; }
    logLines = [];
    log("# harness log: case_id key value...");
    idx = -1;
    lastWin = "";
    lastTr = -1;
    running = true;
    // Q9: record the external's state before anything is changed
    log("startup ---");
    outlet(0, "gettransients");
    outlet(0, "getphasesync");
    outlet(0, "getwindowsize");
    outlet(0, "getlatency");
    outlet(3, "starting", cases.length, "cases");
    schedule(500, nextCase);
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

function nextCase() {
    if (!running) { return; }
    idx++;
    if (idx >= cases.length) { finish(); return; }
    var c = cases[idx];
    var win = c.win + " " + c.fftover + " " + c.overlap;
    var wait = SETTLE_MS;
    if (win !== lastWin) {
        outlet(0, "windowsize", c.win);
        outlet(0, "fftover", c.fftover);
        outlet(0, "oversamp", c.overlap);
        lastWin = win;
        wait = REINIT_MS;
    }
    // scaling order: amp left, freq left, amp right, freq right
    outlet(0, "scaling", c.X, c.Y, c.x, c.y);
    outlet(0, "qfactor", c.q);
    outlet(0, "qexp", c.e);
    outlet(0, "phasesync", c.ps);
    outlet(0, "transients", c.tr ? "on" : "off");
    if (c.tr !== lastTr) { lastTr = c.tr; wait = REINIT_MS; }   // toggling transients re-initialises the engine
    outlet(0, "reset");
    schedule(wait, startCase);
}

function startCase() {
    if (!running) { return; }
    var c = cases[idx];
    outlet(3, "case", idx + 1, "of", cases.length, c.id);
    log(c.id + " ---");
    outlet(0, "getlatency");
    outlet(1, "open", folder + "stimuli/" + c.stim + ".wav");
    outlet(2, "samptype", "float32");
    outlet(2, "open", folder + "renders/" + c.id + ".aif");
    outlet(2, 1);   // start recording
    outlet(1, 1);   // start playback
}

function bang() {
    // [sfplay~] reports the end of the stimulus file
    if (inlet !== 0 || !running || idx < 0) { return; }
    schedule(TAIL_MS, stopCase);
}

function stopCase() {
    outlet(2, 0);   // stop recording, closes the file
    schedule(GAP_MS, nextCase);
}

function finish() {
    running = false;
    writeLog();
    outlet(3, "done", cases.length, "cases");
}

function anything() {
    // replies from supervp.cross~ (inlet 1), e.g. "latency 42.6"
    if (inlet !== 1) { return; }
    var a = arrayfromargs(arguments);
    var id = (idx >= 0 && idx < cases.length) ? cases[idx].id : "startup";
    log(id + " " + messagename + " " + a.join(" "));
}
