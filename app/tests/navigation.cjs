// Tests of the car map's guidance: node app/tests/navigation.cjs [git revision]
//
// Runs the functions of app/carqml/TileMap.qml themselves (cut out of the file,
// no QML engine) with made-up fixes, a clock of its own and made-up answers of
// the routing server. No network, no Qt. Exit status 1 when something fails.
const fs = require("node:fs"), vm = require("node:vm"), path = require("node:path");
const { execFileSync } = require("node:child_process");
const root = path.resolve(__dirname, "../.."), file = "app/carqml/TileMap.qml";
const rev = process.argv[2];
const lines = (rev ? execFileSync("git", ["show", rev + ":" + file], { cwd: root, encoding: "utf8" })
                   : fs.readFileSync(path.join(root, file), "utf8")).split("\n");

const functions = [];
for (let i = 0; i < lines.length; ++i) {
    if (!/^    function \w+\(/.test(lines[i])) continue;
    const start = i;
    if (!/\}\s*(\/\/.*)?$/.test(lines[i])) while (lines[++i].trimEnd() !== "    }") {}
    functions.push({ start, text: lines.slice(start, i + 1).join("\n") });
}

// Metres near the equator, as TileMap._metres() counts them.
const m = 111320;
let now = 1e12;                                  // the clock (ms)
class Clock extends Date {
    constructor(...a) { if (a.length) super(...a); else super(now); }
    static now() { return now; }
}
const coordinate = (latitude, longitude) => ({ latitude, longitude, isValid: true,
    distanceTo(o) { return m * Math.hypot(latitude - o.latitude, longitude - o.longitude); } });
const at = (x, y) => coordinate(y / m, x / m);
const fix = (x, y, direction = -1, speed) => ({ latitudeValid: true, longitudeValid: true,
    directionValid: direction >= 0, direction, speedValid: speed !== undefined, speed, coordinate: at(x, y) });
const noFix = { latitudeValid: false, longitudeValid: false, coordinate: at(0, 0) };

// A route along points (metres) with maneuvers at the given ones, 10 m/s.
function route(points, turns) {
    const cum = [0];
    for (let i = 1; i < points.length; ++i)
        cum.push(cum[i - 1] + Math.hypot(points[i][0] - points[i - 1][0], points[i][1] - points[i - 1][1]));
    return { coords: points.map(([x, y]) => [x / m, y / m]), distance: cum.at(-1), duration: cum.at(-1) / 10,
             delay: 0, jams: [], tt: false, via: "", cum,
             steps: turns.map((idx, i) => ({ idx, lon: points[idx][0] / m, lat: points[idx][1] / m,
                 t: cum[idx] / 10, dist: i + 1 < turns.length ? cum[turns[i + 1]] - cum[idx] : 0,
                 text: "step " + i, dir: 0, road: "" })) };
}
function map() {
    const log = [];
    const t = vm.createContext({
        console, Date: Clock, QtPositioning: { coordinate }, Qt: { formatTime: () => "" },
        XMLHttpRequest: class { open(a, url) { t.sent = { url }; } setRequestHeader() {} send(b) { t.sent.body = b; } abort() {} },
        gps: { position: noFix }, centerLat: 0, centerLon: 0, follow: true, zoom: 16, navZoom: 17, drivingZoom: 16,
        _manualZoomUntil: 0, speedKmh: 36, pin: null, previewDest: null, previewing: false, previewRoutes: [],
        previewSel: 0, previewLabel: "", _previewGen: 0, previewBusy: false, previewAuto: false, previewNote: "",
        previewStarted() {},
        navigating: false, destinationLabel: "", summary: "", nextInstruction: "", nextDistance: "", nextRoad: "",
        maneuverDir: 0, nextLanes: [], nextRoundabout: null, trafficDelayS: 0, fasterRoute: null, remainingM: 0,
        remainingS: 0, etaText: "", arrivalM: 35, offRouteM: 45, _routeCoords: [], _routeCum: [], _steps: [],
        _curStep: 0, _destCoord: null, _totalM: 0, _totalS: 0, _offCount: 0, _lastReroute: 0, _rerouting: false,
        _routeGen: 0, _routeRev: 0, _routeTT: false, _jams: [], _delayTotal: 0, _routeAt: 0, _passedFixes: 0,
        _progM: 0, _progAt: 0, _progKnown: false, _onRoute: false, _progJump: null,
        _tripGen: 0, tripBusy: false, tripFailed: false, tripLabel: "", finalDest: null, resumeDest: null,
        avoid: "", avoidRefused: false, routingUrl: "https://router.example", trafficKey: "", _ttRouting: false,
        _trafficXhr: null, _trafficSent: 0, _trafficAt: 0, _fasterMutedUntil: 0, _fasterShown: 0,
        _est: null, estimated: false, carSpeed: -1, _carScale: 1, _carOdd: 0, _gpsMps: 0, _gpsAt: 0, _estAt: 0,
        _estRun: 0, _estPast: 0, _estHeldAt: 0, _estEndAt: 0, _estStep: 0, _estFrom: 0, _slackM: 0, _tunnels: null,
        _lastSeen: null, _fixSavedAt: 0, _fixLogged: true, _carLat: 0, _carLon: 0, _animatePan: true, _dispHeading: 0,
        positionSource: "auto", positionFrom: "", _useCar: false, _carPos: null, _carLast: null, _carSeen: null,
        _phone: null, _carAgree: 0, _carBad: 0, _carJumps: 0, _carNeed: 3, _carDir: -1, _carDirAt: null,
        _apartSum: 0, _apartN: 0, _apartAt: 0, _nowhere: noFix
    });
    Object.defineProperty(t, "_fix", { get: () => t._est || t._carPos || (t.positionSource === "car" ? t._nowhere : t.gps.position) });
    Object.defineProperty(t, "_carSpeedGood", { get: () => t.carSpeed >= 0 && t._carOdd < 5 });
    for (const f of functions) vm.runInContext(f.text, t, { filename: file, lineOffset: f.start });
    t.mlog = s => log.push(s);
    t.recenter = t._resnapIfNeeded = t._autoZoom = t._checkSpeedLimit = () => {};
    t.log = log;
    t.arrivedAt = null;
    return t;
}
// A map that drives this route, with the car at its start.
function drive(points, turns, start = fix(...points[0])) {
    const t = map(), rt = route(points, turns);
    t.gps.position = start;
    t.navigating = true; t.destinationLabel = "there"; t._destCoord = at(...points.at(-1));
    t.reroutes = 0;
    t._reroute = () => { t.reroutes++; t._offCount = 0; t._lastReroute = now; };
    const clear = t.clearRoute;
    t.clearRoute = () => { t.arrivedAt = t.gps.position; clear(); };
    t.rt = rt;
    t._applyRoute(rt);
    return t;
}
function step(t, f, seconds = 1) { now += seconds * 1000; t.gps.position = f; if (t.navigating) t._updateStep(); }

let failed = 0, passed = 0;
function check(what, got, want) {
    const ok = typeof want === "function" ? want(got) : JSON.stringify(got) === JSON.stringify(want);
    ok ? ++passed : ++failed;
    if (!ok) console.log("FAIL " + what + ": " + JSON.stringify(got)
                         + (typeof want === "function" ? "" : ", expected " + JSON.stringify(want)));
}
function test(name, f) {
    const before = failed;
    try { f(); } catch (e) { ++failed; console.log("FAIL " + name + ": " + e.stack.split("\n").slice(0, 3).join(" ")); }
    console.log((failed === before ? "ok   " : "     ") + name);
}

// ---------------------------------------------------------------- progress

test("a later part of the route close by does not skip the turns before it", () => {
    for (const gap of [12, 15, 20, 25, 30, 40, 60]) for (let off = 0; off <= 44; off += 2) {
        const t = drive([[0, 0], [500, 0], [500, 100], [0, 100], [0, gap], [500, gap]], [0, 1, 2, 3, 4, 5]);
        for (let x = 10; x <= 300; x += 10) step(t, fix(x, off, 90, 10));
        check(`gap ${gap} m, GPS ${off} m off`, t._curStep, 1);
    }
});

test("the whole of such a route, GPS 19 m off: every turn, and arrival at its end", () => {
    const pts = [[0, 0], [500, 0], [500, 100], [0, 100], [0, 25], [500, 25]];
    const t = drive(pts, [0, 1, 2, 3, 4, 5]);
    const cum = t.rt.cum, seen = [];
    for (let s = 10; s < cum.at(-1) && t.navigating; s += 10) {
        let i = 0; while (cum[i + 1] <= s) ++i;
        const k = (s - cum[i]) / (cum[i + 1] - cum[i]), a = pts[i], b = pts[i + 1];
        const dir = (Math.atan2(b[0] - a[0], b[1] - a[1]) * 180 / Math.PI + 360) % 360;
        step(t, fix(a[0] + (b[0] - a[0]) * k, a[1] + (b[1] - a[1]) * k + (i === 0 ? 19 : 0), dir, 10));
        if (seen.at(-1) !== t._curStep && t.navigating) seen.push(t._curStep);
    }
    check("turns shown", seen, [1, 2, 3, 4, 5]);
    check("arrived", t.arrivedAt && t.arrivedAt.coordinate.distanceTo(at(500, 25)), d => d !== null && d <= 36);
    check("reroutes", t.reroutes, 0);
});

test("a loop that crosses its own road", () => {
    // East, round a loop to the left and north across the road just driven.
    const pts = [[0, 0], [600, 0], [700, 60], [700, 160], [600, 200], [500, 160], [500, -600]];
    for (const off of [0, 12, 20]) {
        const t = drive(pts, [0, 1, 6]);
        for (let x = 5; x <= 560; x += 5) { step(t, fix(x, -off, 90, 5)); check(`at ${x} m, ${off} m off`, t._curStep, 1); }
    }
});

test("a turn passed without a fix near it", () => {
    const t = drive([[0, 0], [500, 0], [500, 800], [900, 800]], [0, 1, 2, 3]);
    for (let x = 30; x <= 450; x += 30) step(t, fix(x, 0, 90, 30));
    step(t, fix(500, 40, 0, 30)); step(t, fix(500, 70, 0, 30));
    check("moved on to the next turn", t._curStep, 2);
});

test("out of a tunnel, three turns further on", () => {
    const t = drive([[0, 0], [300, 0], [300, 400], [1200, 400], [1200, 1200], [3000, 1200]], [0, 1, 2, 3, 4, 5]);
    for (let x = 20; x <= 200; x += 20) step(t, fix(x, 0, 90, 20));
    step(t, fix(1250, 1200, 90, 20), 125); step(t, fix(1270, 1200, 90, 20));
    check("step", t._curStep, 5);
    check("left", t.remainingM, v => Math.abs(v - 1730) < 5);
});

test("a loop cut short: back on the route after three fixes along it", () => {
    // The route goes 3 km round; the driver takes the direct road to its other side.
    const t = drive([[0, 0], [500, 0], [500, -1500], [600, -1500], [600, 0], [2000, 0]], [0, 1, 2, 3, 4, 5]);
    for (let x = 10; x <= 490; x += 10) step(t, fix(x, 0, 90, 10));
    for (let x = 560; x <= 700; x += 10) step(t, fix(x, 0, 90, 10));
    check("step", t._curStep, 5);
    check("reroutes", t.reroutes, 0);
});

test("there and back on one road", () => {
    const t = drive([[0, 0], [1000, 0], [0, 0], [0, 500]], [0, 1, 2, 3]);
    for (let x = 10; x <= 900; x += 10) { step(t, fix(x, 5, 90, 10)); check("out, at " + x, t._curStep, 1); }
    for (let x = 910; x <= 990; x += 10) step(t, fix(x, 5, 90, 10));
    for (let x = 980; x >= 100; x -= 10) step(t, fix(x, -5, 270, 10));
    check("back", t._curStep, 2);
});

test("standing still beside a later part of the route changes nothing", () => {
    const t = drive([[0, 0], [500, 0], [500, 100], [0, 100], [0, 25], [500, 25]], [0, 1, 2, 3, 4, 5]);
    for (let x = 10; x <= 100; x += 10) step(t, fix(x, 0, 90, 10));
    for (let i = 0; i < 300; ++i) step(t, fix(100 + (i % 3), 19 + (i % 5) - 2, -1, 0));
    check("step", t._curStep, 1);
});

test("off the route it still asks for a new one", () => {
    const t = drive([[0, 0], [2000, 0]], [0, 1]);
    for (let x = 10; x <= 500; x += 10) step(t, fix(x, 0, 90, 10));
    for (let y = 10; y <= 200; y += 10) step(t, fix(500, y, 0, 10));
    check("reroutes", t.reroutes, n => n >= 1);
});

// Repeatable random numbers.
function random(seed) { return () => (seed = (seed * 1103515245 + 12345) % 2147483648) / 2147483648; }
test("400 noisy drives: no turn early, none missed, all arrive", () => {
    const wrong = { early: 0, late: 0, lost: 0 };
    for (let n = 1; n <= 400; ++n) {
        const rnd = random(n * 7919), pts = [[0, 0]], turns = [0];
        let dir = 90;
        for (let i = 0; i < 10; ++i) {
            const len = 150 + rnd() * 900, a = dir * Math.PI / 180, [x, y] = pts.at(-1), k = 1 + Math.floor(rnd() * 6);
            for (let j = 1; j <= k; ++j) pts.push([x + Math.sin(a) * len * j / k, y + Math.cos(a) * len * j / k]);
            turns.push(pts.length - 1);
            dir += (rnd() < 0.5 ? -1 : 1) * (60 + rnd() * 60);
        }
        const t = drive(pts, turns), cum = t.rt.cum, v = 8 + rnd() * 22;
        let bx = 0, by = 0, lateFor = 0, early = false, late = false;
        for (let s = v; s < cum.at(-1) && t.navigating; s += v) {
            let i = 0; while (cum[i + 1] <= s) ++i;
            const k = (s - cum[i]) / (cum[i + 1] - cum[i]), a = pts[i], b = pts[i + 1];
            bx = bx * 0.95 + (rnd() - 0.5) * 6; by = by * 0.95 + (rnd() - 0.5) * 6;       // drifts up to ~20 m
            const d = (Math.atan2(b[0] - a[0], b[1] - a[1]) * 180 / Math.PI + (rnd() - 0.5) * 20 + 360) % 360;
            step(t, fix(a[0] + (b[0] - a[0]) * k + bx, a[1] + (b[1] - a[1]) * k + by, d, v));
            if (!t.navigating) break;
            const next = turns.findIndex(idx => cum[idx] > s);
            if (t._curStep > next && cum[turns[next]] - s > 60) early = true;
            lateFor = t._curStep < next ? lateFor + 1 : 0;
            if (lateFor > 6) late = true;
        }
        for (let i = 0; i < 5; ++i) step(t, fix(pts.at(-1)[0] + bx, pts.at(-1)[1] + by, -1, 0));    // parked
        if (early) ++wrong.early;
        if (late) ++wrong.late;
        if (!t.arrivedAt || t.arrivedAt.coordinate.distanceTo(at(...pts.at(-1))) > 60) ++wrong.lost;
    }
    check("drives with a turn shown early / late / not arrived", wrong, { early: 0, late: 0, lost: 0 });
});

// ---------------------------------------------------------------- no GPS

// Drives the route for real, a second at a time: GPS outside the gaps
// [[from, to] metres], the car's own speed from `sensor` (true m/s -> what it
// reports), `inGap` what the phone sends instead of a fix there (or nothing).
// seen: every second {s: where the car is, m: where the map has it, ...}.
function ride(pts, turns, o) {
    const t = drive(pts, turns, fix(...pts[0], 0, 0)), cum = t.rt.cum, seen = [];
    t._tunnels = o.tunnels === undefined ? null : o.tunnels && o.tunnels.map(([a, b]) => ({ a, b }));
    for (let s = 0; s < (o.until || cum.at(-1)) && t.navigating; ) {
        const v = typeof o.speed === "function" ? o.speed(s, seen.length) : o.speed;
        now += 1000; s = Math.min(cum.at(-1), s + v);
        let i = 0; while (i < pts.length - 2 && cum[i + 1] <= s) ++i;
        const k = (s - cum[i]) / (cum[i + 1] - cum[i]), a = pts[i], b = pts[i + 1];
        const x = a[0] + (b[0] - a[0]) * k, y = a[1] + (b[1] - a[1]) * k;
        const dir = (Math.atan2(b[0] - a[0], b[1] - a[1]) * 180 / Math.PI + 360) % 360;
        if (o.sensor) t.carSpeed = o.sensor(v);
        const gap = o.gaps.some(([from, to]) => s >= from && s < to);
        const p = gap ? o.inGap && o.inGap(x, y, seen.length) : Object.assign(fix(x, y, dir, v),
                                                   { horizontalAccuracyValid: true, horizontalAccuracy: 8 });
        if (p) { t.gps.position = p; t._gotFix(p); }
        if (t.navigating) t._estTick();
        seen.push({ s, v, gap, m: t._progM, step: t._curStep, est: t.estimated, left: t.remainingM, x, y });
    }
    t.seen = seen;
    t.worst = (from, to) => Math.max(...seen.filter(q => q.s >= from && q.s < to).map(q => Math.abs(q.s - q.m)));
    return t;
}
// 1 km, then 5 km of tunnel that bends, with an exit 200 m after it.
const ALP = [[0, 0], [1000, 0], [3000, 500], [5000, 0], [6000, -400], [6200, -400], [6200, -3000]];
const alpCum = route(ALP, [0]).cum, IN = alpCum[1], OUT = alpCum[4];
const alp = o => ride(ALP, [0, 5, 6], Object.assign({ speed: 25, gaps: [[IN, OUT + 60]], tunnels: [[IN, OUT]] }, o));

test("a 5 km tunnel with the car's speed: the map goes on, and so does the card", () => {
    const t = alp({ speed: s => s < 2000 ? 25 : s < 3500 ? 12 : 22, sensor: v => v * 1.03 });
    check("furthest off (m)", t.worst(0, 1e9), v => v < 60);
    check("turn shown in the tunnel", t.seen.filter(q => q.gap).every(q => q.step === 1), true);
    check("marked as an estimate", t.seen.filter(q => q.s > IN + 150 && q.s < OUT).every(q => q.est), true);
    check("and not after it", t.seen.at(-2).est, false);
    check("way left, in the middle", (q => q.left - (alpCum.at(-1) - q.s))(t.seen.find(q => q.s > 3500)), v => Math.abs(v) < 60);
    check("reroutes", t.reroutes, 0);
    check("arrived", t.arrivedAt !== null, true);
    check("the log tells how good it was", t.log.some(l => /GPS is back after \d+ s and \d+ m: the estimate was \d+ m (ahead|behind)/.test(l)), true);
});

test("the same route on a server that doesn't mark tunnels", () => {
    const t = alp({ sensor: v => v, tunnels: null });
    check("furthest off (m)", t.worst(0, 1e9), v => v <= 50);      // the 2 s it waits for a fix
    check("reroutes", t.reroutes, 0);
});

test("a jam in the tunnel: the car stands, the map stands", () => {
    const t = alp({ speed: (s, i) => s > 2500 && i < 400 ? 0 : 25, sensor: v => v, until: 7000 });
    check("furthest off (m)", t.worst(0, 1e9), v => v < 40);
});

test("positions from the mobile network in the tunnel are not believed", () => {
    for (const acc of [90, 800, 3000]) {
        const t = alp({ sensor: v => v, inGap: (x, y) => Object.assign(fix(x + 300, y + 700),
                                     { horizontalAccuracyValid: true, horizontalAccuracy: acc }) });
        check(`accuracy ${acc} m: furthest off`, t.worst(0, 1e9), v => v < 30);
        check(`accuracy ${acc} m: reroutes`, t.reroutes, 0);
    }
});

test("the last position again and again is no GPS", () => {
    const t = alp({ sensor: v => v, inGap: () => Object.assign(fix(990, 0, 90, 25),
                                     { horizontalAccuracyValid: true, horizontalAccuracy: 8 }) });
    check("furthest off (m)", t.worst(0, 1e9), v => v < 30);
    check("reroutes", t.reroutes, 0);
});

test("no speed from the car: the last GPS speed, and no further than the tunnel", () => {
    // Slower inside than before it: the estimate runs ahead and waits outside.
    const t = alp({ speed: s => s < IN ? 25 : 15 });
    check("never beyond", Math.max(...t.seen.filter(q => q.gap).map(q => q.m)), v => v <= OUT + 300);
    check("right again 10 s after it", t.worst(OUT + 210, 1e9), v => v < 30);
    check("the turn after the tunnel", t.seen.filter(q => q.s > OUT + 90 && q.s < OUT + 170).every(q => q.step === 1), true);
    check("reroutes", t.reroutes, 0);
    check("arrived", t.arrivedAt !== null, true);
});

test("a turn passed too early by the estimate comes back", () => {
    const pts = [[0, 0], [2000, 0], [2000, 600], [2000, 3000]];
    const t = ride(pts, [0, 1, 2, 3], { speed: s => s < 500 ? 30 : 20, gaps: [[500, 1800]], tunnels: null });
    check("had passed it", Math.max(...t.seen.filter(q => q.gap).map(q => q.step)), v => v >= 2);
    check("shown again", t.seen.filter(q => q.s > 1830 && q.s < 1960).every(q => q.step === 1), true);
    check("reroutes", t.reroutes, 0);
    check("arrived", t.arrivedAt !== null, true);
});

test("a sensor stuck at 0, or in km/h, is not used", () => {
    for (const sensor of [() => 0, v => v * 3.6]) {
        const t = alp({ sensor });
        check("furthest off (m)", t.worst(0, 1e9), v => v < 40);
        check("said so", t.log.filter(l => /not used/.test(l)).length, 1);
    }
});

test("GPS comes and goes at the end of a tunnel, a street off at first", () => {
    const t = alp({ sensor: v => v, gaps: [[IN, OUT - 200], [OUT - 150, OUT + 30]],
                    inGap: null });
    check("furthest off (m)", t.worst(0, 1e9), v => v < 30);
    const u = alp({ sensor: v => v, gaps: [[IN, OUT + 80]], inGap: (x, y, i) => x > 5950 ? Object.assign(fix(x, y - 80, 110, 25),
                    { horizontalAccuracyValid: true, horizontalAccuracy: 30 }) : null });
    check("reroutes", u.reroutes, 0);
    check("arrived", u.arrivedAt !== null, true);
});

test("the road above the tunnel, with good GPS, is a wrong turn", () => {
    const t = drive(ALP, [0, 5, 6]);
    t._tunnels = [{ a: IN, b: OUT }]; t.carSpeed = 25;
    for (let x = 25; x <= 3000; x += 25) {
        const p = Object.assign(fix(x, x > 1000 ? Math.min(150, (x - 1000) / 2) * -1 : 0, 100, 25),
                                { horizontalAccuracyValid: true, horizontalAccuracy: 10 });
        now += 1000; t.gps.position = p; t._gotFix(p); t._estTick();
    }
    check("reroutes", t.reroutes, v => v >= 1);
});

test("standing at a light or off the route, silence from the GPS estimates nothing", () => {
    const t = ride(ALP, [0, 5, 6], { speed: 25, gaps: [], sensor: v => v, until: 500 });
    const m0 = t._progM;
    t.carSpeed = 0; for (let i = 0; i < 60; ++i) { now += 1000; t._estTick(); }
    check("stayed", [t._progM, t._est], [m0, null]);
    t.carSpeed = 20; t._onRoute = false; for (let i = 0; i < 60; ++i) { now += 1000; t._estTick(); }
    check("off the route", [t._progM, t._est], [m0, null]);
});

test("no arrival on an estimate, and no end of the road passed", () => {
    const t = ride(ALP, [0, 5, 6], { speed: 25, gaps: [[alpCum[5] + 500, 1e9]], sensor: v => v });
    for (let i = 0; i < 30; ++i) { now += 1000; t._estTick(); }
    check("still on the way", [t.navigating, Math.round(t._progM)], [true, Math.round(alpCum.at(-1))]);
});

test("a new route in the tunnel: the estimate goes on along it", () => {
    const t = alp({ sensor: v => v, until: 3000 }), left = t.remainingM;
    const rt = route(ALP, [0, 5, 6]); rt.tunnels = [{ a: 1, b: 4 }];
    t._applyRoute(rt, true);
    check("same place", t.remainingM, v => Math.abs(v - left) < 5);
    now += 1000; t._estTick();
    check("25 m on", Math.round(left - t.remainingM), v => Math.abs(v - 25) < 5);
    check("its tunnel", t._tunnels.map(q => [Math.round(q.a), Math.round(q.b)]), [[IN, OUT].map(Math.round)]);
    t.clearRoute();
    check("over with the route", [t._est, t.estimated], [null, false]);
});

test("TomTom is asked for tunnels, and its answer read", () => {
    const t = map();
    check("asked", /&sectionType=tunnel(&|$)/.test(t._ttUrl(at(0, 0), at(1, 1), "")), true);
    const r = t._parseTomTom({ legs: [{ points: [0, 1, 2, 3].map(i => ({ longitude: i, latitude: 0 })) }],
        sections: [{ sectionType: "TUNNEL", startPointIndex: 1, endPointIndex: 2 }] });
    check("read", r.tunnels, [{ a: 1, b: 2 }]);
});

// ------------------------------------------------------ the car's GPS or the phone's

// Drives a line of points for real at v m/s, a second at a time. phone(q) and
// car(q) say what each GPS reports at q = {i, x, y, v, dir}: {x, y, acc,
// speed, dir} (missing: nothing), true for the truth. shown: where the map has it.
function both(o) {
    const pts = o.pts || [[0, 0], [20000, 0]], t = o.route ? drive(pts, [0, pts.length - 1], noFix) : map();
    const cum = route(pts, [0]).cum, shown = [];
    t.positionSource = o.mode || "auto"; t.gps.position = noFix;
    if (o.tunnels) t._tunnels = o.tunnels.map(([a, b]) => ({ a, b }));
    for (let i = 0, s = 0; i < o.secs; ++i) {
        const v = typeof o.v === "function" ? o.v(i) : o.v === undefined ? 20 : o.v;
        now += 500; s += v;
        let k = 0; while (k < pts.length - 2 && cum[k + 1] <= s) ++k;
        const f = (s - cum[k]) / (cum[k + 1] - cum[k]), a = pts[k], b = pts[k + 1];
        const q = { i, v, s, x: a[0] + (b[0] - a[0]) * f, y: a[1] + (b[1] - a[1]) * f,
                    dir: (Math.atan2(b[0] - a[0], b[1] - a[1]) * 180 / Math.PI + 360) % 360 };
        if (o.sensor !== false) t.carSpeed = v;
        const truth = { x: q.x, y: q.y, acc: 5, speed: v, dir: q.dir };
        const say = g => { const r = g && g(q); return r === true ? truth : r ? Object.assign({}, truth, r) : null; };
        const p = say(o.phone), c = say(o.car);
        if (p) {
            t.gps.position = Object.assign(fix(p.x, p.y, v > 0.8 ? p.dir : -1, p.speed),
                                           { horizontalAccuracyValid: true, horizontalAccuracy: p.acc });
            t._gotPhoneFix(t.gps.position);
        }
        now += 500;
        if (c) for (let n = 0; n < (o.rate || 1); ++n) t._gotCarFix(c.y / m, c.x / m, c.acc, c.speed, c.dir);
        if (t._useCar && t.positionSource === "auto") t._carTick();
        if (o.route && t.navigating) t._estTick();
        const at = t._fix.latitudeValid ? t._fix.coordinate : null;
        shown.push({ i, from: t.positionFrom, off: at ? Math.hypot(at.longitude * m - q.x, at.latitude * m - q.y) : null,
                     at, s, dir: t._fix.direction, est: t._est !== null });
    }
    t.shown = shown;
    t.froms = shown.map(w => w.from).filter((w, i, a) => i === 0 || w !== a[i - 1]);
    t.off = (a, b) => Math.max(...shown.slice(a, b).map(w => w.off === null ? 1e9 : w.off));
    return t;
}
const near = q => ({ x: q.x + 2, y: q.y - 2 });      // what a user measured: 1 to 3 m

test("automatic: the car's GPS once it agrees with the phone's", () => {
    for (const rate of [1, 10]) {
        const t = both({ secs: 60, phone: () => true, car: near, rate });
        check("first the phone's, then the car's", t.froms, ["phone", "car"]);
        check("within seconds", t.shown.findIndex(w => w.from === "car"), v => v >= 2 && v <= 5);
        check("off (m)", t.off(0, 60), v => v < 25);
    }
});

test("automatic: one second of the car's messages is one look at them", () => {
    const t = map(); let n = 0; t._gotFix = () => n++;
    for (let i = 0; i < 100; ++i) { now += 100; t._gotCarFix(0.1, 0.1 + i * 2 / m, 3, 20, 90); }
    check("positions taken in 10 s", n, v => v >= 9 && v <= 12);
});

test("automatic: phone GPS off, the car's alone and at once", () => {
    const t = both({ secs: 30, car: near });
    check("source", t.froms, ["car"]);
    check("off (m)", t.off(0, 30), v => v < 5);
});

test("automatic: phone GPS switched off on the way", () => {
    const t = both({ secs: 60, phone: q => q.i < 30, car: near });
    check("source", t.froms, ["phone", "car"]);
    const u = both({ secs: 60, phone: q => q.i < 30, car: q => q.i >= 29 && near(q) });
    check("the car's only came then", u.froms, ["phone", "car"]);
    check("taken soon", u.shown.findIndex(w => w.from === "car"), v => v <= 37);
});

test("automatic: only the mobile network left on the phone", () => {
    const t = both({ secs: 40, phone: q => ({ x: q.x + 900, acc: 1200 }), car: near });
    check("the car's from the start on", t.froms.at(-1), "car");
    check("off (m)", t.off(2, 40), v => v < 5);
});

test("automatic: a car without a position", () => {
    const t = both({ secs: 30, phone: () => true });
    check("source", t.froms, ["phone"]);
});

test("automatic: the car's stops, hangs, or is somewhere else: the phone's", () => {
    const cases = { stops: q => q.i < 20 && near(q), hangs: q => q.i < 20 ? near(q) : { x: 402, y: -2 },
                    "is 500 m off": q => q.i < 20 ? near(q) : { x: q.x, y: q.y + 500 },
                    "says 300 m": q => q.i < 20 ? near(q) : { x: q.x, y: q.y, acc: 300 } };
    for (const [what, car] of Object.entries(cases)) {
        const t = both({ secs: 60, phone: () => true, car });
        check(what + ": source", t.froms, ["phone", "car", "phone"]);
        check(what + ": off at most (m)", t.off(0, 60), v => v <= 85);          // 4 s behind, for a moment
        check(what + ": off later (m)", t.off(26, 60), v => v <= 15);
        check(what + ": said so once", t.log.filter(l => /not using the car's GPS/.test(l)).length, 1);
    }
    // Wrong from the start: never used.
    const t = both({ secs: 60, phone: () => true, car: q => ({ x: q.x + 400 }) });
    check("never right: source", t.froms, ["phone"]);
});

test("automatic: one wild position changes nothing", () => {
    const t = both({ secs: 40, phone: () => true, car: q => q.i === 20 ? { x: q.x, y: q.y + 2000 } : near(q) });
    check("off (m)", t.off(0, 40), v => v < 25);
    const u = both({ secs: 40, car: q => q.i === 20 ? { x: q.x, y: q.y + 2000 } : near(q) });
    check("also without the phone's (m)", u.off(0, 40), v => v < 25);
});

test("automatic: back to the car's when it is right again, not at once", () => {
    const t = both({ secs: 90, phone: () => true, car: q => q.i >= 20 && q.i < 40 ? { y: q.y + 500 } : near(q) });
    check("source", t.froms, ["phone", "car", "phone", "car"]);
    check("after some seconds", t.shown.findLastIndex(w => w.from === "phone"), v => v >= 47 && v <= 52);
});

test("automatic: a stop at a light, the car silent meanwhile", () => {
    const t = both({ secs: 90, v: i => i >= 20 && i < 60 ? 0 : 20, phone: () => true, car: q => (q.v > 0 || q.i < 22) && near(q) });
    check("not dropped", t.log.filter(l => /not using/.test(l)), []);
    check("off (m)", t.off(0, 90), v => v < 25);
    check("the car's again", t.shown.at(-1).from, "car");
});

test("always the phone's, always the car's", () => {
    const wild = q => ({ x: q.x, y: q.y + 500 });
    const p = both({ mode: "phone", secs: 30, phone: () => true, car: near });
    check("phone", [p.froms, p.off(0, 30) < 15], [["phone"], true]);
    const c = both({ mode: "car", secs: 30, phone: () => true, car: wild });
    check("car, even where the phone disagrees", [c.froms, Math.round(c.off(5, 30))], [["car"], 500]);
    const n = both({ mode: "car", secs: 30, phone: () => true });
    check("a car without one: no position", [n.froms, n.shown.every(w => w.at === null)], [[""], true]);
    const q = both({ mode: "phone", secs: 30, car: near });
    check("the phone without one: no position", [q.froms, q.shown.every(w => w.at === null)], [[""], true]);
});

test("changing it on the way", () => {
    const t = both({ secs: 20, phone: () => true, car: near });
    check("automatic", t.positionFrom, "car");
    t.positionSource = "phone"; t._resetSource();
    now += 500; t._gotCarFix(1, 1, 3, 20, 90);
    check("the car's no more", [t._carPos, t.positionFrom], [null, ""]);
    t._gotPhoneFix(t.gps.position);
    check("the phone's", t.positionFrom, "phone");
    t.positionSource = "car"; t._resetSource();
    check("none until the car sends one", t._fix.latitudeValid, false);
    t._gotCarFix(0, 500 / m, 3, 20, 90);
    check("the car's", [t.positionFrom, t._fix.latitudeValid], ["car", true]);
});

test("a car that sends no heading, or no speed", () => {
    const t = both({ secs: 40, pts: [[0, 0], [400, 0], [400, 4000]], car: q => ({ x: q.x, y: q.y, dir: -1, speed: -1 }) });
    check("east, then north", [t.shown[10].dir, t.shown[35].dir].map(Math.round), [90, 0]);
    check("the car's speed sensor", t.speedKmh, 72);
    t._carScale = 0.95;                                       // learnt from the phone's
    for (let i = 1; i < 30; ++i) { now += 1000; t._gotCarFix((4000 + i * 20) / m, 400 / m, -1, -1, -1); }
    check("its own speed teaches it nothing", t._carScale, 0.95);
});

test("tunnel: the car counts on, the phone is lost", () => {
    const o = { route: true, pts: ALP, secs: 380, tunnels: [[IN, OUT]] };
    const dark = q => q.s >= IN && q.s < OUT + 60;
    for (const phone of [q => !dark(q), q => dark(q) ? { x: q.x + 300, y: q.y + 700, acc: 30 } : true]) {
        const t = both(Object.assign({}, o, { phone, car: near }));
        check("the car's all the way", t.froms, ["phone", "car"]);
        check("no estimate", t.shown.slice(5, 370).some(w => w.est), false);
        check("off (m)", t.off(5, 370), v => v < 25);
        check("reroutes", t.reroutes, 0);
    }
});

test("tunnel: both lost, or the car's wanders off: the estimate", () => {
    const o = { route: true, pts: ALP, secs: 380, tunnels: [[IN, OUT]] };
    const dark = q => q.s >= IN && q.s < OUT + 60;
    for (const car of [q => !dark(q) && near(q), q => dark(q) ? { x: 990, y: 0 } : near(q),
                       q => dark(q) ? { x: q.x, y: q.y + (q.s - IN) * 0.3, acc: 20 } : near(q)]) {
        const t = both(Object.assign({}, o, { phone: q => !dark(q), car }));
        check("estimated in the middle", t.shown.slice(100, 250).every(w => w.est), true);
        check("off (m)", t.off(5, 370), v => v <= 60);
        check("reroutes", t.reroutes, 0);
    }
});

test("the log of it names no place", () => {
    const t = both({ secs: 700, phone: () => true, car: q => q.i % 200 > 150 ? { y: q.y + 500 } : near(q) });
    check("lines", t.log.length, v => v > 3);
    check("no coordinates", t.log.filter(l => /\d\.\d{3}/.test(l)), []);
    check("how far apart", t.log.some(l => /car and phone GPS \d+ m apart on average/.test(l)), true);
});

// ------------------------------------------------------- distance and time

test("distance and time follow the road", () => {
    const u = [[0, 0], [0, 500], [100, 500], [100, 0]];
    let t = drive(u, [0, 3], fix(0, 0, 0));
    check("U-shaped road, at its start", [t.remainingM, t.remainingS], [1100, 110]);
    let last = 1100, back = 0;
    for (let y = 10; y <= 490; y += 10) { step(t, fix(0, y, 0, 10)); if (t.remainingM > last + 1) ++back; last = t.remainingM; }
    check("half way up", t.remainingM, v => Math.abs(v - 610) <= 10);
    check("never longer again", back, 0);
    t = drive(u, [0, 3], noFix);
    check("before the first fix", [t.remainingM, t.remainingS], [1100, 110]);
    t = drive([[0, 0], [1000, 0]], [0, 1], fix(0, 30, 90));
    step(t, fix(400, 30, 90, 10), 40);
    check("beside the road", [t.remainingM, t.remainingS], [600, 60]);
});

test("arrival at the end of the road, the building 80 m from it", () => {
    const t = drive([[0, 0], [1000, 0]], [0, 1]);
    t._destCoord = at(1000, 80);
    for (let x = 10; x <= 970; x += 10) step(t, fix(x, 0, 90, 10));
    check("not before", t.navigating, true);
    for (let x = 980; x <= 1000; x += 10) step(t, fix(x, 0, 90, 10));
    check("there", t.navigating, false);
});

test("a traffic update describes the route from where the car is on it", () => {
    const pts = [[0, 0], [500, 0], [500, 100], [0, 100], [0, 25], [2500, 25]];
    const t = drive(pts, [0, 1, 2, 3, 4, 5]);
    for (let x = 10; x <= 100; x += 10) step(t, fix(x, 19, 90, 10));
    t.trafficKey = "k";
    t._refreshTraffic(t._copyCoord(t.gps.position.coordinate));
    const p = JSON.parse(t.sent.body).supportingPoints[0];
    check("first point ahead", [Math.round(p.longitude * m), Math.round(p.latitude * m)], [500, 0]);
});

// -------------------------------------------------------- routing requests

// The server's answers, one per request (the last one repeats): [status, body].
function ask(t, answers, o) {
    const urls = [];
    t._getJson = (url, ms, cb) => {
        const [status, body] = answers[Math.min(urls.length, answers.length - 1)];
        urls.push(url);
        const text = typeof body === "string" ? body : JSON.stringify(body || "");
        let data = null;
        if (status === 200) try { data = JSON.parse(text); } catch (e) { }
        cb(data, status === "timeout" ? null : { status, responseText: text });
    };
    let got = null;
    t._fetchRoutes(at(0, 0), at(500, 0), Object.assign({ bearing: -1, alts: 0 }, o), r => { got = r.length; });
    return { got, excluded: urls.map(u => /[?&]exclude=toll/.test(u)), urls };
}
const good = [200, { code: "Ok", routes: [{ distance: 500, duration: 50, geometry: { coordinates: [[0, 0], [500 / m, 0]] },
    legs: [{ steps: [{ maneuver: { type: "depart", location: [0, 0] }, distance: 500, duration: 50, name: "" },
                     { maneuver: { type: "arrive", location: [500 / m, 0] }, distance: 0, duration: 0, name: "" }] }] }] }];

test("a server in trouble does not switch off what to avoid", () => {
    for (const status of [0, 429, 500, 502, 503, "timeout"]) {
        const t = map(); t.avoid = "toll";
        const r = ask(t, [[status, ""]], { bearing: 90, alts: 2 });
        check(status + ": remembered as refused", t.avoidRefused, false);
        check(status + ": asked once, with it", [r.got, r.excluded], [0, [true]]);
        check(status + ": the next request has it", ask(t, [good]).excluded, [true]);
    }
});
test("a server that cannot avoid is remembered; no way without tolls is not", () => {
    let t = map(); t.avoid = "toll";
    let r = ask(t, [[400, { code: "InvalidValue" }], good]);
    check("InvalidValue", [t.avoidRefused, r.got, r.excluded], [true, 1, [true, false]]);
    t = map(); t.avoid = "toll";
    r = ask(t, [[400, { code: "NoRoute" }], good]);
    check("NoRoute", [t.avoidRefused, r.got, r.excluded], [false, 1, [true, false]]);
    t = map(); t.avoid = "toll";
    r = ask(t, [[400, { code: "NoSegment" }], good], { bearing: 90 });
    check("no road in our direction", [t.avoidRefused, r.got, r.excluded], [false, 1, [true, true]]);
    t = map(); t.avoid = "toll";
    r = ask(t, [[400, "bad request"], good]);
    check("a refusal in other words", [t.avoidRefused, r.got, r.excluded], [false, 1, [true, false]]);
    t = map();
    r = ask(t, [[400, { code: "NoRoute" }]]);
    check("no way at all", [r.got, r.urls.length], [0, 1]);
});
test("a route without turns or a line is none", () => {
    const t = map();
    check("no steps", ask(t, [[200, { code: "Ok", routes: [{ distance: 5, geometry: { coordinates: [[0, 0], [1, 1]] }, legs: [] }] }]]).got, 0);
    t.avoid = "toll";
    const r = ask(t, [[200, "<html>"]], { bearing: 90 });
    check("a sign-in page", [r.got, r.excluded, t.avoidRefused], [0, [true], false]);
});

// ------------------------------------------------------ changing the trip

function trip() {
    const t = drive([[0, 0], [500, 0], [1000, 0]], [0, 1, 2]);
    t.asked = [];
    t._fetchRoutes = (from, to, o, cb) => t.asked.push(cb);
    return t;
}
const state = t => [t.navigating, t.destinationLabel, t._destCoord && Math.round(t._destCoord.longitude * m),
                    t.nextInstruction, t.finalDest && t.finalDest.label, t.resumeDest && t.resumeDest.label];

test("a stop without a route leaves the trip as it was", () => {
    const t = trip(), before = state(t);
    t.navigateVia(at(500, 500), "charger");
    step(t, fix(50, 0, 90, 10));
    check("while waiting", [state(t), t.tripBusy], [before, true]);
    t.asked[0]([]);
    step(t, fix(60, 0, 90, 10));
    check("after it failed", [state(t), t.tripBusy, t.tripFailed, t.tripLabel], [before, false, true, "charger"]);
});
test("a stop with a route: the trip's own destination comes after it", () => {
    const t = trip();
    t.navigateVia(at(500, 500), "charger");
    t.asked[0]([route([[0, 0], [500, 0], [500, 500]], [0, 1, 2])]);
    check("driving there", state(t), [true, "charger", 500, "step 1", "there", null]);
    t.clearRoute();
    check("after it", [t.navigating, t.resumeDest.label], [false, "there"]);
    t.resumeTrip();
    t.asked[1]([]);
    check("no way on yet: still on offer", [t.navigating, t.resumeDest && t.resumeDest.label, t.tripFailed], [false, "there", true]);
    t.resumeTrip();
    check("asked again: the note goes", t.tripFailed, false);
    t.asked[2]([route([[0, 0], [1000, 0]], [0, 1])]);
    check("on the way", state(t), [true, "there", 1000, "step 1", null, null]);
});
test("a second stop keeps the first trip's destination", () => {
    const t = trip();
    t.navigateVia(at(500, 500), "one"); t.asked[0]([route([[0, 0], [500, 500]], [0, 1])]);
    t.navigateVia(at(300, 300), "two"); t.asked[1]([route([[0, 0], [300, 300]], [0, 1])]);
    check("state", [t.destinationLabel, t.finalDest.label], ["two", "there"]);
});
test("of two requests the last one counts; an ended trip stays ended", () => {
    const t = trip(), to = x => [route([[0, 0], [x, 0]], [0, 1])];
    t.navigateVia(at(100, 0), "one"); t.navigateVia(at(200, 0), "two");
    t.asked[1](to(200)); t.asked[0](to(100));
    check("destination", t.destinationLabel, "two");
    t.navigateVia(at(300, 0), "three");
    t.clearRoute();
    t.asked[2](to(300));
    check("ended", [t.navigating, t.tripBusy], [false, false]);
});
test("a reroute of the old trip that comes late does not replace the new one", () => {
    const t = trip();
    t._requestRoute(at(0, 0), t._destCoord, -1);
    t.navigateVia(at(500, 500), "charger");
    t.asked[1]([route([[0, 0], [500, 500]], [0, 1])]);
    t.asked[0]([route([[0, 0], [1000, 0]], [0, 1])]);
    check("route", [t.destinationLabel, Math.round(t._routeCoords.at(-1)[1] * m)], ["charger", 500]);
});

test("the stop knows what it is for, also once it is over", () => {
    const t = trip();
    t.stopKind = "charging";
    t.navigateVia(at(500, 500), "pump", "fuel");
    check("asked", t.stopKind, "charging");          // the stop driven to is still the old one
    t.asked[0]([route([[0, 0], [500, 500]], [0, 1])]);
    t.clearRoute();
    check("after it", [t.stopKind, t.resumeDest.label], ["fuel", "there"]);
});

// ------------------------------------------------------- stations nearby

function stations() {
    const t = map();
    t.sentAll = [];
    t.XMLHttpRequest = class {
        open(a, url) { this.url = url; t.sentAll.push(this); }
        send() {}
        answer(list) { this.readyState = 4; this.status = 200; this.responseText = JSON.stringify(list); this.onreadystatechange(); }
    };
    t.XMLHttpRequest.DONE = 4;
    t.hereCoord = () => at(0, 0);
    Object.assign(t, { stationModel: [], stationSearching: false, stationRadiusKm: 25, _stationKind: "charging",
                       _stationGen: 0, _stationHere: null, _stationSeen: {},
                       stationWiden: { on: false, start() { this.on = true; }, stop() { this.on = false; } } });
    return t;
}
const hit = (id, x, type, name, tags = {}) => ({ osm_type: "node", osm_id: id, lat: "0", lon: String(x / m), type, name,
    display_name: (name ? name + ", " : "") + "1, High Street, Old Town, City", extratags: tags });
const listed = t => t.stationModel.map(s => [s.address.text, s.sub]);

test("petrol stations: nearest first, no bars and no private pumps", () => {
    const t = stations();
    t.findStations("fuel");
    check("asked for", /[&]amenity=fuel&/.test(t.sentAll[0].url), true);
    t.sentAll[0].answer([
        hit(1, 900, "fuel", "Shell", { brand: "Shell", opening_hours: "24/7" }),
        hit(2, 300, "fuel", "", { brand: "Neste" }),
        hit(3, 100, "bar", "Fuel"), hit(4, 200, "fuel", "Depot", { access: "private" }),
        hit(5, 1200, "fuel", "Corner Garage", { brand: "OMV" })]);
    check("list", listed(t), [["Neste", "1, High Street, Old Town"], ["Shell", "24/7 · 1, High Street"],
                              ["Corner Garage", "OMV · 1, High Street"]]);
    check("few: looks further", [t.stationSearching, t.stationWiden.on], [true, true]);
});
test("chargers: power and points as before", () => {
    const t = stations();
    t.findStations("charging");
    check("asked for", /[&]amenity=charging_station&/.test(t.sentAll[0].url), true);
    t.sentAll[0].answer([hit(1, 100, "charging_station", "", { operator: "Grid", capacity: "4", "socket:type2:output": "22 kW" }),
                         hit(2, 200, "charging_station", "")]);
    check("list", listed(t), [["Grid", "22 kW · 4 points"], ["Charging station", "1, High Street, Old Town"]]);
});
test("a late answer to the search before is not mixed in", () => {
    const t = stations();
    t.findStations("charging"); t.findStations("fuel");
    t.sentAll[1].answer([hit(1, 100, "fuel", "Shell")]);
    t.sentAll[0].answer([hit(2, 50, "charging_station", "Grid")]);
    check("list", t.stationModel.map(s => s.address.text), ["Shell"]);
});

// ----------------------------------------------------------------- the log

test("the log names no place", () => {
    const t = map();
    check("tile", t._tileName("https://tile.example/key123/17/69000/45000.png?apikey=x"), "https://tile.example, zoom 17");
});

console.log(`${passed} checks passed, ${failed} failed (${rev || "working tree"})`);
process.exitCode = failed ? 1 : 0;
