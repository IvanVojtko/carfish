import QtQuick 2.6
import QtPositioning 5.0
import QtGraphicalEffects 1.0

// The UI projected to the head unit. Plain QtQuick (no Silica): it renders
// offscreen at the car's resolution (CarScreen sizes this root to the
// negotiated content rect) and receives the car's touch events.
//
// Layout follows Android Auto's: a full-screen map under floating dark cards
// (a navigation rail, map buttons, turn / trip cards and a "now playing"
// card). It reflows between landscape and portrait from the aspect ratio
// alone, so the same scene works on a wide dashboard or a tall portrait head
// unit.
Rectangle {
    id: root

    // Preview-only: Controller sets this true to run a no-input nav self-test.
    property bool previewTest: false
    onPreviewTestChanged: if (previewTest && navMap && navMap._selfTest) navMap._selfTest()
    // Preview-only: open the full-screen map state / search overlay / a nav
    // self-test, so stills can show those states (host preview).
    Component.onCompleted: {
        if (typeof previewExpanded !== "undefined" && previewExpanded === "1")
            root.mapExpanded = true
        if (typeof previewPane !== "undefined" && previewPane.length)
            root.activeApp = previewPane
        if (typeof previewSearch !== "undefined" && previewSearch === "1") {
            root.mapExpanded = true; root.searching = true
            root.searchText = (typeof previewSearchText !== "undefined" && previewSearchText)
                              ? previewSearchText : "Main Street 12"
            searchPreview.start()
        }
        if (typeof previewRoute !== "undefined" && previewRoute)
            routePreview.start()
        if (typeof previewNav !== "undefined" && previewNav === "1") {
            root.mapExpanded = true; navPreview.start()
        }
        if (typeof previewPlaces !== "undefined" && previewPlaces === "1") {
            root.mapExpanded = true; root.searching = true
        }
        if (typeof previewChargers !== "undefined" && previewChargers === "1")
            chargersPreview.start()
        if (typeof previewQueue !== "undefined" && previewQueue === "1")
            root.showQueue = true
        if (typeof previewHeadingUp !== "undefined" && previewHeadingUp === "1")
            hdgPreview.start()
    }
    // Preview-only: force heading-up rotation (no GPS off-car) to check the map
    // rotates and the compass turns.
    Timer {
        id: hdgPreview; interval: 700
        onTriggered: if (root.navMap) { root.navMap._dispHeading = 40; carScreen.mapHeadingUp = true; root.navMap.speedKmh = 48 }
    }
    // Preview-only: fetch a real route (PREVIEW_ROUTE=lat,lon;lat,lon) through
    // the configured routing server.
    Timer {
        id: routePreview; interval: 700
        onTriggered: if (root.navMap) {
            var p = previewRoute.split(";"), a = p[0].split(","), b = p[1].split(",")
            root.mapExpanded = true
            root.navMap._requestRoute({ latitude: +a[0], longitude: +a[1] },
                                      { latitude: +b[0], longitude: +b[1] }, -1)
        }
    }
    // Preview-only: open the charger list (live Overpass query) once the map loads.
    Timer {
        id: chargersPreview; interval: 700
        onTriggered: { root.mapExpanded = true; root.openChargers() }
    }
    // Preview-only: run the destination search once the map has loaded, so a
    // still shows live (distance-sorted) results.
    Timer {
        id: searchPreview; interval: 700
        onTriggered: if (root.navMap) {
            // PREVIEW_CENTER=lat,lon searches from there (no GPS on the desk).
            if (typeof previewCenter !== "undefined" && previewCenter) {
                var ll = previewCenter.split(",")
                root.navMap.centerLat = parseFloat(ll[0]); root.navMap.centerLon = parseFloat(ll[1])
            }
            root.navMap.search(root.searchText)
        }
    }
    // Preview-only: fill a sample navigation state once the map has loaded, so a
    // still shows the turn card + arrival bar without needing the network.
    Timer {
        id: navPreview; interval: 700
        onTriggered: if (root.navMap) {
            root.navMap.navigating = true
            root.navMap.destinationLabel = "Main Street 12"
            root.navMap.nextInstruction = "Turn right onto Mannerheimintie"
            root.navMap.nextDistance = "300 m"
            root.navMap.maneuverDir = 4
            root.navMap.summary = "12 km · 18 min"
            root.navMap.etaText = "14:32"
            root.navMap.speedKmh = 48
            root.navMap.remainingM = 12000
            // PREVIEW_LIMIT=<n> shows a posted speed limit (48 km/h > 40 = speeding).
            // A trailing "i" ("50i") shows it as an inferred country default.
            if (typeof previewLimit !== "undefined" && previewLimit) {
                root.navMap.speedLimit = parseInt(previewLimit)
                root.navMap.speedLimitInferred = /i$/.test(previewLimit)
            }
            // PREVIEW_STOP=1 heads to a charging stop; =resume shows the
            // "Continue to …" card that follows it.
            if (typeof previewStop !== "undefined" && previewStop) {
                var fin = { coord: QtPositioning.coordinate(48.1374, 11.5755),
                            label: "Marienplatz, Marienplatz 8, München" }
                if (previewStop === "resume") { root.navMap.navigating = false; root.navMap.resumeDest = fin }
                else { root.navMap.destinationLabel = "IONITY München"; root.navMap.finalDest = fin }
            }
            // PREVIEW_EV_PCT=<n> sets the car's charge so stills can show the
            // amber/red arrival states and the low-battery warning.
            var soc = (typeof previewEvPct !== "undefined" && previewEvPct) ? parseInt(previewEvPct) : 72
            if (typeof carScreen !== "undefined" && carScreen && carScreen.setEnergy)
                carScreen.setEnergy(soc, Math.round(soc * 2.9), true, soc < 15) // ~290 km at 100%
        }
    }

    // Route a diagnostic line to the device's durable log (~/carfish.log)
    // via the C++ carScreen bridge; a no-op in the plain host preview.
    function mlog(s) {
        if (typeof carScreen !== "undefined" && carScreen)
            carScreen.log("map: " + s)
        else
            console.log("map: " + s)
    }

    // --- orientation & metrics (everything scales off the shorter edge) ---
    // NB: these bindings reference their siblings via the explicit `root.`
    // prefix. A bare reference (e.g. `pad`) to another of root's own custom
    // properties fails dependency tracking here: the value is computed once and
    // then never updated when the dependency changes, which leaves the derived
    // sizes stuck (seen as NaN) and every pane zero-sized. `root.pad` tracks
    // correctly. Keep the prefix on every internal reference below.
    // One lane arrow (TileMap.nextLanes shapes) into a w x h lane icon: a
    // stem from the bottom centre that bends the way the lane goes.
    function drawLaneArrow(ctx, w, h, shape, col) {
        var lw = Math.max(2, w * 0.13), hd = w * 0.3
        var cx = w * 0.5, by = h * 0.97
        var pts
        switch (shape) {
        case 2: pts = [[cx, by], [cx, h * 0.55], [w * 0.2, h * 0.16]]; break           // slight left
        case 3: pts = [[cx, by], [cx, h * 0.55], [w * 0.8, h * 0.16]]; break           // slight right
        case 4: pts = [[cx, by], [cx, h * 0.42], [w * 0.06, h * 0.42]]; break          // left
        case 5: pts = [[cx, by], [cx, h * 0.42], [w * 0.94, h * 0.42]]; break          // right
        case 6: pts = [[cx, by], [cx, h * 0.34], [w * 0.1, h * 0.7]]; break            // sharp left
        case 7: pts = [[cx, by], [cx, h * 0.34], [w * 0.9, h * 0.7]]; break            // sharp right
        case 8: pts = [[w * 0.7, by], [w * 0.7, h * 0.2], [w * 0.26, h * 0.2], [w * 0.26, h * 0.62]]; break // u-turn left
        case 9: pts = [[w * 0.3, by], [w * 0.3, h * 0.2], [w * 0.74, h * 0.2], [w * 0.74, h * 0.62]]; break // u-turn right
        default: pts = [[cx, by], [cx, h * 0.05]]                                      // straight / none
        }
        var n = pts.length, ax = pts[n - 1][0], ay = pts[n - 1][1]
        var ang = Math.atan2(ay - pts[n - 2][1], ax - pts[n - 2][0])
        // stop the stem short of the tip so the head stays sharp
        var sx = ax - Math.cos(ang) * hd * 0.8, sy = ay - Math.sin(ang) * hd * 0.8
        ctx.strokeStyle = col; ctx.fillStyle = col
        ctx.lineWidth = lw; ctx.lineCap = "round"; ctx.lineJoin = "round"
        ctx.beginPath(); ctx.moveTo(pts[0][0], pts[0][1])
        for (var i = 1; i < n - 1; i++) ctx.lineTo(pts[i][0], pts[i][1])
        ctx.lineTo(sx, sy); ctx.stroke()
        ctx.beginPath(); ctx.moveTo(ax, ay)
        ctx.lineTo(ax - Math.cos(ang - 0.6) * hd, ay - Math.sin(ang - 0.6) * hd)
        ctx.lineTo(ax - Math.cos(ang + 0.6) * hd, ay - Math.sin(ang + 0.6) * hd)
        ctx.closePath(); ctx.fill()
    }

    readonly property bool landscape: width >= height
    readonly property real unit: Math.min(width, height)
    readonly property real pad: Math.round(root.unit * 0.025)
    readonly property real rad: Math.round(root.unit * 0.03)
    // Smallest comfortable touch target, in head-unit pixels (~160 dpi panels).
    // Proportional sizes are floored to it, so small screens like an 800x480
    // Hyundai still get usable buttons; large screens keep their proportions.
    readonly property real touch: 44

    // Right-hand drive (car Settings screen): the whole layout mirrors so the
    // nav rail and map controls sit on the driver's side.
    readonly property bool rhd: typeof carScreen !== "undefined" && !!carScreen
                                && carScreen.rightHandDrive === true

    // --- layout ---
    // The map fills the whole screen; everything else floats over it as dark
    // rounded cards: a slim rail pill at the edge (left, or bottom in
    // portrait), a column of round map buttons beside it, and the now-playing
    // card on the far side.
    //
    // The rail's thickness: thin like Android Auto's, but never below a
    // comfortable touch size (800x480 head units). Capped by the height on
    // very wide screens (e.g. a 1920x640 strip).
    readonly property real railT: Math.round(root.landscape
        ? Math.max(root.touch * 1.4, Math.min(width * 0.075, height * 0.16))
        : Math.max(root.touch * 1.4, height * 0.085))
    readonly property real railGap: Math.round(root.pad * 0.6)   // rail pill to the screen edge
    readonly property real railX: root.landscape ? (root.rhd ? width - root.railGap - root.railT : root.railGap)
                                                 : root.railGap
    readonly property real railY: root.landscape ? root.railGap : height - root.railGap - root.railT
    readonly property real railW: root.landscape ? root.railT : width - root.railGap * 2
    readonly property real railH: root.landscape ? height - root.railGap * 2 : root.railT
    // Rail buttons: the main apps (coloured), then apps + settings at the far end.
    readonly property int navCount: navModel.count + 2
    readonly property real navGap: Math.round(root.pad * 0.7)
    readonly property real clockL: Math.round(root.railT * (root.landscape ? 0.62 : 1.1)) // the clock's share of the rail
    readonly property real navBtn: Math.round(Math.min(root.railT * 0.7,
        ((root.landscape ? root.railH : root.railW) - root.clockL - root.pad * 2
         - (root.navCount + 1) * root.navGap) / root.navCount))

    // content box (beside / above the rail): the other panes (apps, phone,
    // settings, search) fill it.
    readonly property real cx: root.landscape && !root.rhd ? root.railX + root.railT : 0
    readonly property real cw: root.landscape ? (root.rhd ? root.railX : width - root.cx) : width
    readonly property real ch: root.landscape ? height : root.railY
    readonly property real sx: root.cx + root.pad
    readonly property real sy: root.pad
    readonly property real sw: root.cw - root.pad * 2
    readonly property real sh: root.ch - root.pad * 2

    // which rail item is active: "maps"/"media" show the dashboard, "apps" the
    // app launcher, "phone" the phone screen, "settings" the car settings.
    readonly property bool onDash: activeApp === "maps" || activeApp === "media"

    // The now-playing card: a column on the far side (landscape) or a strip
    // above the rail (portrait); wide enough for its buttons on small screens.
    readonly property real medMinW: Math.round(root.touch * 4.4)
    readonly property real medW: root.landscape ? Math.round(Math.max(root.medMinW, root.sw * 0.3)) : root.sw
    readonly property real medH: root.landscape ? root.sh
                                                : Math.round(Math.max(root.touch * 2.4, root.sh * 0.19))
    readonly property real medX: root.landscape ? (root.rhd ? root.sx : root.sx + root.sw - root.medW) : root.sx
    readonly property real medY: root.landscape ? root.sy : root.sy + root.sh - root.medH

    // The part of the map no card covers. Map overlays (turn card, buttons,
    // trip card) are laid out inside it and the car is kept at its centre.
    // Expanded (full-screen map), music shrinks to a bar along the bottom.
    readonly property real freeX: root.mapExpanded || !root.landscape ? root.cx
                                  : (root.rhd ? root.medX + root.medW : root.cx)
    readonly property real freeW: root.mapExpanded || !root.landscape ? root.cw
                                  : (root.rhd ? root.cx + root.cw - root.freeX : root.medX - root.freeX)
    readonly property real freeY: 0
    readonly property real freeH: root.mapExpanded ? root.sy + root.sh - root.minibarH
                                                   : (root.landscape ? height : root.medY)

    // --- theme (night mode comes from the HU's sensor, via CarScreen) ---
    // themeOverride: preview stills only (0 day, 1 night); -1 follows the car.
    property int themeOverride: -1
    readonly property bool night: root.themeOverride >= 0 ? root.themeOverride === 1 : carScreen.nightMode
    readonly property color bg:       night ? "#07090c" : "#e9eef3"
    readonly property color surface:  night ? "#14181d" : "#ffffff"
    readonly property color surface2: night ? "#222830" : "#dde6ef"
    readonly property color fg:       night ? "#eef3f8" : "#0b1620"
    readonly property color dim:      night ? "#94a1ae" : "#5a6b7b"
    readonly property color accent:   "#4c8dff"
    readonly property color accent2:  "#34c759"
    // The chrome floating over the map stays dark in both themes (like
    // Android Auto): it reads on light and dark tiles alike.
    readonly property color chrome:    "#f20e1114"
    readonly property color chromeBtn: "#f21a1f25"
    readonly property color chromeFg:  "#f2f5f8"
    readonly property color chromeDim: "#9aa6b2"
    readonly property color turnGreen: "#17704a"
    readonly property color etaGreen:  "#62e394"
    readonly property color playCyan:  "#3fd4ef"

    // --- interactive state ---
    property string activeApp: "maps"
    // Whether the music player is playing (false with no player open).
    readonly property bool playing: hasMedia && root.mediaSrc.playing
    // Tap the map to expand it full-screen (media collapses to a bottom
    // minibar); tap the minibar to return to split view (Android Auto style).
    property bool mapExpanded: false
    readonly property real minibarH: Math.round(Math.max(root.unit * 0.12, Math.min(root.unit * 0.16, root.touch * 1.6)))
    // destination search / navigation (driven by MapPane, id realMap)
    property bool searching: false
    property string searchText: ""
    // Saved-place picking: "home"/"work" while the search is choosing that
    // place (the next result tapped is saved instead of navigated to).
    property string pickPlace: ""
    onSearchingChanged: if (!searching) { pickPlace = ""; chargerMode = false }
    // The search overlay is listing EV charging stations instead of geocoding.
    property bool chargerMode: false
    function openChargers() {
        root.searchText = ""; root.pickPlace = ""
        root.chargerMode = true; root.searching = true
        if (root.navMap) root.navMap.findChargers()
    }
    onPickPlaceChanged: if (root.navMap) root.navMap.geocodeModel = [] // no stale results
    readonly property bool havePlaces: typeof carScreen !== "undefined" && carScreen
                                       && carScreen.places !== undefined
    // Navigate to a saved/recent place {label, lat, lon} and close the search.
    function goToPlace(pl, bumpRecent) {
        if (!pl || !root.navMap) return
        root.navMap.navigateTo(QtPositioning.coordinate(pl.lat, pl.lon), pl.label)
        if (bumpRecent) carScreen.addRecentPlace(pl.label, pl.lat, pl.lon) // move to the top
        root.searching = false; root.searchText = ""
    }
    // "Marienplatz, Marienplatz 8, München" -> title + rest.
    // Older recents hold Nominatim's full display_name; a house number alone
    // ("8/1, Marienplatz, …") keeps the street in the title.
    function splitLabel(label) {
        var p = String(label || "").split(",").map(function(x) { return x.trim() })
        var n = /^[0-9]/.test(p[0]) && p.length > 1 ? 2 : 1
        return { title: p.slice(0, n).join(", "), sub: p.slice(n, n + 2).join(", ") }
    }
    // Lower-case and strip accents so "munchen" matches "München".
    readonly property var _fold: ({
        "á":"a","ä":"a","à":"a","â":"a","ã":"a","å":"a","ą":"a","č":"c","ć":"c","ç":"c",
        "ď":"d","é":"e","ě":"e","ë":"e","è":"e","ê":"e","ę":"e","í":"i","ì":"i","î":"i",
        "ï":"i","ĺ":"l","ľ":"l","ł":"l","ň":"n","ń":"n","ñ":"n","ó":"o","ô":"o","ö":"o",
        "ò":"o","õ":"o","ő":"o","ŕ":"r","ř":"r","š":"s","ś":"s","ß":"ss","ť":"t","ú":"u",
        "ů":"u","ü":"u","ù":"u","û":"u","ű":"u","ý":"y","ÿ":"y","ž":"z","ź":"z","ż":"z"
    })
    function foldText(t) {
        return String(t || "").toLowerCase().replace(/[^\u0000-\u007f]/g, function(ch) {
            return root._fold[ch] !== undefined ? root._fold[ch] : ch
        })
    }
    // Saved places (Home, Work, recent destinations) matching what's typed,
    // listed above the online results: instant, and they work offline.
    // Every typed word must appear in the place's name/label.
    function savedMatches(q) {
        if (!root.havePlaces || root.pickPlace || root.chargerMode) return []
        var words = foldText(q).split(/\s+/).filter(function(w) { return w.length > 0 })
        if (!words.length || foldText(q).trim().length < 2) return []
        var here = root.navMap ? root.navMap.hereCoord() : null
        var cands = [], pl = carScreen.places || {}, rec = carScreen.recentPlaces || []
        if (pl.home) cands.push({ kind: "home", name: "Home", place: pl.home })
        if (pl.work) cands.push({ kind: "work", name: "Work", place: pl.work })
        for (var i = 0; i < rec.length; i++) cands.push({ kind: "recent", name: "", place: rec[i] })
        var out = []
        for (var j = 0; j < cands.length && out.length < 4; j++) {
            var c = cands[j], hay = foldText(c.name + " " + c.place.label), ok = true
            for (var w = 0; w < words.length && ok; w++) ok = hay.indexOf(words[w]) >= 0
            if (!ok) continue
            var coord = QtPositioning.coordinate(c.place.lat, c.place.lon)
            var sp = splitLabel(c.place.label)
            out.push({ address: { text: c.place.label }, coordinate: coord,
                       title: c.name || sp.title, sub: c.name ? sp.title : sp.sub,
                       _dist: here ? here.distanceTo(coord) : undefined,
                       _kind: c.kind, _place: c.place })
        }
        return out
    }
    property bool showQueue: false   // the play-queue / track-list overlay
    readonly property var navMap: (realMap.status === Loader.Ready && realMap.item) ? realMap.item : null
    readonly property bool navigating: navMap ? navMap.navigating : false

    // Live media backend (MPRIS), exposed by CarScreen as `media`. Falls back to
    // placeholder content when no player is present.
    // A preview still can hand in a sample player instead (mediaSrc).
    property var mediaSrc: (typeof media !== "undefined") ? media : null
    readonly property bool hasMedia: !!root.mediaSrc && root.mediaSrc.hasPlayer

    color: bg

    Behavior on color { ColorAnimation { duration: 250 } }

    // ---------------------------------------------------------------- icon
    // One reusable glyph painter, selected by name. Immediate render target so
    // it paints synchronously under the offscreen render control.
    Component {
        id: iconPainter
        Canvas {
            property string name: "maps"
            property color col: root.fg
            renderStrategy: Canvas.Immediate
            renderTarget: Canvas.Image
            antialiasing: true
            onColChanged: requestPaint()
            onNameChanged: requestPaint()
            // An icon created while its pane is hidden (the transport buttons
            // with no music player open) is not drawn then: draw it when shown.
            onVisibleChanged: if (visible) requestPaint()
            Component.onCompleted: requestPaint()
            onPaint: {
                var ctx = getContext("2d");
                ctx.reset();
                var w = width, h = height;
                ctx.strokeStyle = col;
                ctx.fillStyle = col;
                ctx.lineWidth = Math.max(2, w * 0.08);
                ctx.lineJoin = "round";
                ctx.lineCap = "round";
                if (name === "maps") {
                    ctx.beginPath();
                    ctx.arc(w * 0.5, h * 0.4, w * 0.22, Math.PI, 2 * Math.PI);
                    ctx.lineTo(w * 0.5, h * 0.82);
                    ctx.closePath();
                    ctx.stroke();
                    ctx.beginPath();
                    ctx.arc(w * 0.5, h * 0.4, w * 0.08, 0, 2 * Math.PI);
                    ctx.fill();
                } else if (name === "media") {
                    ctx.beginPath();
                    ctx.moveTo(w * 0.38, h * 0.72);
                    ctx.lineTo(w * 0.38, h * 0.28);
                    ctx.lineTo(w * 0.72, h * 0.20);
                    ctx.lineTo(w * 0.72, h * 0.62);
                    ctx.stroke();
                    ctx.beginPath();
                    ctx.arc(w * 0.30, h * 0.72, w * 0.10, 0, 2 * Math.PI);
                    ctx.arc(w * 0.64, h * 0.62, w * 0.10, 0, 2 * Math.PI);
                    ctx.fill();
                } else if (name === "phone") {
                    ctx.beginPath();
                    ctx.moveTo(w * 0.28, h * 0.22);
                    ctx.quadraticCurveTo(w * 0.22, h * 0.28, w * 0.30, h * 0.46);
                    ctx.quadraticCurveTo(w * 0.42, h * 0.66, w * 0.60, h * 0.72);
                    ctx.quadraticCurveTo(w * 0.74, h * 0.76, w * 0.78, h * 0.66);
                    ctx.lineTo(w * 0.62, h * 0.54);
                    ctx.lineTo(w * 0.52, h * 0.60);
                    ctx.quadraticCurveTo(w * 0.44, h * 0.54, w * 0.40, h * 0.46);
                    ctx.lineTo(w * 0.46, h * 0.36);
                    ctx.closePath();
                    ctx.stroke();
                } else if (name === "games") {
                    // a game controller: body with two grips, a d-pad, two buttons
                    ctx.beginPath();
                    ctx.moveTo(w * 0.32, h * 0.30);
                    ctx.lineTo(w * 0.68, h * 0.30);
                    ctx.quadraticCurveTo(w * 0.88, h * 0.30, w * 0.90, h * 0.58);
                    ctx.quadraticCurveTo(w * 0.92, h * 0.80, w * 0.74, h * 0.72);
                    ctx.lineTo(w * 0.64, h * 0.62);
                    ctx.lineTo(w * 0.36, h * 0.62);
                    ctx.lineTo(w * 0.26, h * 0.72);
                    ctx.quadraticCurveTo(w * 0.08, h * 0.80, w * 0.10, h * 0.58);
                    ctx.quadraticCurveTo(w * 0.12, h * 0.30, w * 0.32, h * 0.30);
                    ctx.closePath();
                    ctx.stroke();
                    ctx.lineWidth = Math.max(2, w * 0.06);
                    ctx.beginPath();
                    ctx.moveTo(w * 0.24, h * 0.46); ctx.lineTo(w * 0.40, h * 0.46);
                    ctx.moveTo(w * 0.32, h * 0.38); ctx.lineTo(w * 0.32, h * 0.54);
                    ctx.stroke();
                    ctx.beginPath();
                    ctx.arc(w * 0.62, h * 0.49, w * 0.045, 0, 2 * Math.PI);
                    ctx.fill();
                    ctx.beginPath();
                    ctx.arc(w * 0.72, h * 0.41, w * 0.045, 0, 2 * Math.PI);
                    ctx.fill();
                } else if (name === "apps") {
                    var r = w * 0.09, g = w * 0.20;
                    for (var i = 0; i < 2; i++)
                        for (var j = 0; j < 2; j++) {
                            ctx.beginPath();
                            ctx.arc(w * 0.5 + (i === 0 ? -g : g), h * 0.5 + (j === 0 ? -g : g), r, 0, 2 * Math.PI);
                            ctx.fill();
                        }
                } else if (name === "back") {
                    ctx.beginPath();
                    ctx.moveTo(w * 0.60, h * 0.25);
                    ctx.lineTo(w * 0.38, h * 0.5);
                    ctx.lineTo(w * 0.60, h * 0.75);
                    ctx.stroke();
                } else if (name === "play") {
                    ctx.beginPath();
                    ctx.moveTo(w * 0.36, h * 0.26);
                    ctx.lineTo(w * 0.36, h * 0.74);
                    ctx.lineTo(w * 0.74, h * 0.5);
                    ctx.closePath();
                    ctx.fill();
                } else if (name === "pause") {
                    ctx.fillRect(w * 0.34, h * 0.26, w * 0.12, h * 0.48);
                    ctx.fillRect(w * 0.54, h * 0.26, w * 0.12, h * 0.48);
                } else if (name === "prev" || name === "next") {
                    var s = name === "next" ? 1 : -1, cxp = w * 0.5;
                    ctx.beginPath();
                    ctx.moveTo(cxp - s * w * 0.18, h * 0.28);
                    ctx.lineTo(cxp + s * w * 0.06, h * 0.5);
                    ctx.lineTo(cxp - s * w * 0.18, h * 0.72);
                    ctx.closePath();
                    ctx.fill();
                    ctx.fillRect(cxp + s * w * 0.12 - (s > 0 ? 0 : w * 0.08), h * 0.28, w * 0.08, h * 0.44);
                } else if (name === "moon") {
                    ctx.beginPath();
                    ctx.arc(w * 0.5, h * 0.5, w * 0.26, 0, 2 * Math.PI);
                    ctx.fill();
                    ctx.fillStyle = root.surface;
                    ctx.beginPath();
                    ctx.arc(w * 0.60, h * 0.42, w * 0.24, 0, 2 * Math.PI);
                    ctx.fill();
                } else if (name === "hangup") {
                    // the phone handset, rotated down (ending a call)
                    ctx.save();
                    ctx.translate(w * 0.5, h * 0.5);
                    ctx.rotate(135 * Math.PI / 180);
                    ctx.translate(-w * 0.5, -h * 0.5);
                    ctx.beginPath();
                    ctx.moveTo(w * 0.28, h * 0.22);
                    ctx.quadraticCurveTo(w * 0.22, h * 0.28, w * 0.30, h * 0.46);
                    ctx.quadraticCurveTo(w * 0.42, h * 0.66, w * 0.60, h * 0.72);
                    ctx.quadraticCurveTo(w * 0.74, h * 0.76, w * 0.78, h * 0.66);
                    ctx.lineTo(w * 0.62, h * 0.54);
                    ctx.lineTo(w * 0.52, h * 0.60);
                    ctx.quadraticCurveTo(w * 0.44, h * 0.54, w * 0.40, h * 0.46);
                    ctx.lineTo(w * 0.46, h * 0.36);
                    ctx.closePath();
                    ctx.fill();
                    ctx.restore();
                } else if (name === "mute" || name === "unmute") {
                    // microphone capsule (two arcs + sides, no roundedRect in Qt5.6)
                    ctx.beginPath();
                    ctx.arc(w * 0.5, h * 0.32, w * 0.08, Math.PI, 2 * Math.PI);
                    ctx.lineTo(w * 0.58, h * 0.46);
                    ctx.arc(w * 0.5, h * 0.46, w * 0.08, 0, Math.PI);
                    ctx.closePath();
                    ctx.stroke();
                    ctx.beginPath();
                    ctx.arc(w * 0.5, h * 0.50, w * 0.17, 0.15 * Math.PI, 0.85 * Math.PI);
                    ctx.stroke();
                    ctx.beginPath();
                    ctx.moveTo(w * 0.5, h * 0.67);
                    ctx.lineTo(w * 0.5, h * 0.80);
                    ctx.stroke();
                    if (name === "mute") { // a slash through it
                        ctx.beginPath();
                        ctx.moveTo(w * 0.26, h * 0.20);
                        ctx.lineTo(w * 0.74, h * 0.80);
                        ctx.stroke();
                    }
                } else if (name === "backspace") {
                    ctx.beginPath();
                    ctx.moveTo(w * 0.34, h * 0.30);
                    ctx.lineTo(w * 0.78, h * 0.30);
                    ctx.lineTo(w * 0.78, h * 0.70);
                    ctx.lineTo(w * 0.34, h * 0.70);
                    ctx.closePath();
                    ctx.moveTo(w * 0.34, h * 0.30);
                    ctx.lineTo(w * 0.16, h * 0.5);
                    ctx.lineTo(w * 0.34, h * 0.70);
                    ctx.stroke();
                } else if (name === "home") {
                    ctx.beginPath();
                    ctx.moveTo(w * 0.16, h * 0.48);
                    ctx.lineTo(w * 0.5, h * 0.18);
                    ctx.lineTo(w * 0.84, h * 0.48);
                    ctx.moveTo(w * 0.26, h * 0.40);
                    ctx.lineTo(w * 0.26, h * 0.80);
                    ctx.lineTo(w * 0.74, h * 0.80);
                    ctx.lineTo(w * 0.74, h * 0.40);
                    ctx.stroke();
                    ctx.fillRect(w * 0.43, h * 0.58, w * 0.14, h * 0.22);
                } else if (name === "work") {
                    ctx.beginPath();
                    ctx.rect(w * 0.16, h * 0.34, w * 0.68, h * 0.44);
                    ctx.moveTo(w * 0.38, h * 0.34);
                    ctx.lineTo(w * 0.38, h * 0.22);
                    ctx.lineTo(w * 0.62, h * 0.22);
                    ctx.lineTo(w * 0.62, h * 0.34);
                    ctx.moveTo(w * 0.16, h * 0.54);
                    ctx.lineTo(w * 0.84, h * 0.54);
                    ctx.stroke();
                } else if (name === "bolt") {
                    ctx.beginPath();
                    ctx.moveTo(w * 0.58, h * 0.10);
                    ctx.lineTo(w * 0.24, h * 0.56);
                    ctx.lineTo(w * 0.48, h * 0.56);
                    ctx.lineTo(w * 0.40, h * 0.90);
                    ctx.lineTo(w * 0.76, h * 0.42);
                    ctx.lineTo(w * 0.52, h * 0.42);
                    ctx.closePath();
                    ctx.fill();
                } else if (name === "settings") {
                    // gear: a thick ring with eight square teeth
                    var gx = w * 0.5, gy = h * 0.5;
                    ctx.lineCap = "butt";
                    ctx.lineWidth = Math.max(2, w * 0.13);
                    for (var t = 0; t < 8; t++) {
                        var a = t * Math.PI / 4;
                        ctx.beginPath();
                        ctx.moveTo(gx + Math.cos(a) * w * 0.24, gy + Math.sin(a) * h * 0.24);
                        ctx.lineTo(gx + Math.cos(a) * w * 0.38, gy + Math.sin(a) * h * 0.38);
                        ctx.stroke();
                    }
                    ctx.lineWidth = Math.max(2, w * 0.12);
                    ctx.beginPath();
                    ctx.arc(gx, gy, w * 0.21, 0, 2 * Math.PI);
                    ctx.stroke();
                } else if (name === "recent") {
                    ctx.beginPath();
                    ctx.arc(w * 0.5, h * 0.5, w * 0.32, 0, 2 * Math.PI);
                    ctx.moveTo(w * 0.5, h * 0.30);
                    ctx.lineTo(w * 0.5, h * 0.5);
                    ctx.lineTo(w * 0.64, h * 0.60);
                    ctx.stroke();
                } else if (name === "plus" || name === "minus") {
                    ctx.beginPath();
                    ctx.moveTo(w * 0.24, h * 0.5); ctx.lineTo(w * 0.76, h * 0.5);
                    if (name === "plus") { ctx.moveTo(w * 0.5, h * 0.24); ctx.lineTo(w * 0.5, h * 0.76); }
                    ctx.stroke();
                } else if (name === "search") {
                    ctx.beginPath();
                    ctx.arc(w * 0.44, h * 0.44, w * 0.24, 0, 2 * Math.PI);
                    ctx.moveTo(w * 0.62, h * 0.62); ctx.lineTo(w * 0.82, h * 0.82);
                    ctx.stroke();
                } else if (name === "close") {
                    ctx.beginPath();
                    ctx.moveTo(w * 0.28, h * 0.28); ctx.lineTo(w * 0.72, h * 0.72);
                    ctx.moveTo(w * 0.72, h * 0.28); ctx.lineTo(w * 0.28, h * 0.72);
                    ctx.stroke();
                }
            }
        }
    }

    // --------------------------------------------------------- navigation rail
    // A dark pill floating at the screen edge: the time, the main apps as
    // coloured circles (a ring marks the open one), then the app launcher and
    // settings at the far end.
    ListModel {
        id: navModel
        ListElement { key: "maps"; icon: "maps"; tint: "#2fae6e" }
        ListElement { key: "media"; icon: "media"; tint: "#f26b3a" }
        ListElement { key: "phone"; icon: "phone"; tint: "#3b82f6" }
        ListElement { key: "games"; icon: "games"; tint: "#7c3aed" }
    }
    function openApp(key) {
        root.activeApp = key
        if (key === "maps") root.mapExpanded = true       // focus the map
        else if (key === "media") root.mapExpanded = false // split, show now-playing
    }
    Rectangle {
        id: rail
        x: root.railX; y: root.railY; width: root.railW; height: root.railH
        radius: Math.round(root.railT * 0.36)
        color: root.chrome
        z: 50

        // The time (the head unit often has its own, but it may be hidden).
        Text {
            id: clockText
            property date now: new Date()
            Timer { interval: 10000; running: true; repeat: true; onTriggered: clockText.now = new Date() }
            x: root.landscape ? (parent.width - width) / 2 : (root.clockL - width) / 2 + root.pad * 0.5
            y: root.landscape ? (root.clockL - height) / 2 + root.pad * 0.5 : (parent.height - height) / 2
            color: root.chromeFg; font.bold: true
            font.pixelSize: Math.round(root.railT * (root.landscape ? 0.24 : 0.3))
            text: Qt.formatTime(now, "H:mm")
        }

        Component {
            id: railButton
            Item {
                id: rb
                property string key: ""
                property string icon: ""
                property color tint: "transparent"
                readonly property bool active: root.activeApp === key
                width: root.navBtn; height: width
                // The open app: a ring around its circle.
                Rectangle {
                    anchors.centerIn: parent
                    width: parent.width + Math.max(4, parent.width * 0.14); height: width; radius: width / 2
                    color: "transparent"
                    border.width: Math.max(2, Math.round(parent.width * 0.045))
                    border.color: rb.active ? root.chromeFg : "transparent"
                }
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: Math.round(parent.width * 0.04)
                    radius: width / 2
                    color: rb.tint.a > 0 ? rb.tint : (rb.active ? "#3a434e" : "transparent")
                    opacity: rbArea.pressed ? 0.7 : 1
                }
                Loader {
                    id: rbIcon
                    anchors.centerIn: parent
                    width: parent.width * 0.52; height: width
                    sourceComponent: iconPainter
                }
                Binding { target: rbIcon.item; property: "name"; value: rb.icon }
                Binding { target: rbIcon.item; property: "col"; value: rb.tint.a > 0 ? "white" : root.chromeFg }
                MouseArea { id: rbArea; anchors.fill: parent; onClicked: root.openApp(rb.key) }
            }
        }

        Grid {
            id: railMain
            columns: root.landscape ? 1 : navModel.count
            rows: root.landscape ? navModel.count : 1
            // Right-hand drive: Maps nearest the driver on a bottom rail too.
            layoutDirection: root.rhd ? Qt.RightToLeft : Qt.LeftToRight
            columnSpacing: root.navGap * 1.4
            rowSpacing: root.navGap * 1.4
            x: root.landscape ? (parent.width - width) / 2 : root.clockL + root.pad
            y: root.landscape ? root.clockL + root.pad : (parent.height - height) / 2
            Repeater {
                model: navModel
                Loader {
                    sourceComponent: railButton
                    onLoaded: { item.key = key; item.icon = icon; item.tint = tint }
                }
            }
        }
        Grid {
            id: railEnd
            columns: root.landscape ? 1 : 2
            rows: root.landscape ? 2 : 1
            columnSpacing: root.navGap
            rowSpacing: root.navGap
            x: root.landscape ? (parent.width - width) / 2 : parent.width - width - root.pad
            y: root.landscape ? parent.height - height - root.pad : (parent.height - height) / 2
            Loader {
                sourceComponent: railButton
                onLoaded: { item.key = "apps"; item.icon = "apps" }
            }
            Loader {
                sourceComponent: railButton
                onLoaded: { item.key = "settings"; item.icon = "settings" }
            }
        }
    }

    // ---------------------------------------------------------------- map pane
    // The map fills the screen behind everything. Its overlays live in mapUi,
    // the part no card covers, and the car is kept at that part's centre.
    Item {
        id: mapPane
        visible: root.onDash
        anchors.fill: parent

        // Live OSM map: the self-contained TileMap (tiles + GPS + Nominatim
        // search + OSRM routing). QtLocation's osm plugin fails to load on this
        // device, so TileMap is the single map backend on phone and sim alike.
        Loader {
            id: realMap
            anchors.fill: parent
            source: Qt.resolvedUrl("TileMap.qml")
            onStatusChanged: root.mlog("map status=" + status + (status === Loader.Error ? " ERROR" : ""))
        }
        // Where the car sits in the free area. Navigating, like Android Auto:
        // two thirds across, clear of the turn and trip cards at the driver's
        // edge, and (heading-up) lower down, so more of the road ahead shows.
        // Fixed fractions, not the cards' edges: those change with the text.
        readonly property real carFx: !root.navigating ? 0.5 : (root.rhd ? 0.32 : 0.68)
        // In 3D it sits near the bottom: the view is the road ahead.
        readonly property real carFy: root.navMap && root.navMap._tilted ? 0.78
                                    : (root.navigating && root.navMap && root.navMap.headingUp ? 0.64 : 0.5)
        Binding { target: realMap.item; property: "focusX"; when: realMap.status === Loader.Ready
                  value: Math.round(root.freeX + root.freeW * mapPane.carFx - root.width / 2) }
        Binding { target: realMap.item; property: "focusY"; when: realMap.status === Loader.Ready
                  value: Math.round(root.freeY + root.freeH * mapPane.carFy - root.height / 2) }
        Binding { target: realMap.item; property: "night"; value: root.night; when: realMap.status === Loader.Ready }
        // The map credit in the free area's bottom corner, under the speed badge.
        Binding { target: realMap.item; property: "creditRightMargin"; when: realMap.status === Loader.Ready
                  value: Math.round(root.width - root.freeX - root.freeW + root.pad) }
        Binding { target: realMap.item; property: "creditVMargin"; when: realMap.status === Loader.Ready
                  value: Math.round(root.height - root.freeY - root.freeH + root.pad * 0.3) }
        // Tap the map (in split view) to expand it full-screen.
        MouseArea {
            anchors.fill: parent
            enabled: !root.mapExpanded
            onClicked: root.mapExpanded = true
        }

        Item {
            id: mapUi
            x: root.freeX; y: root.freeY; width: root.freeW; height: root.freeH
            Behavior on width { NumberAnimation { duration: 220; easing.type: Easing.InOutQuad } }
            Behavior on height { NumberAnimation { duration: 220; easing.type: Easing.InOutQuad } }

            // Round map buttons in a column at the driver's edge; the cards
            // (search / turn / trip) start to the right of it.
            readonly property real btn: Math.round(Math.max(root.unit * 0.085, root.touch))
            readonly property real colX: root.rhd ? width - root.pad - btn : root.pad
            readonly property real cardX: root.rhd ? root.pad : root.pad * 2 + btn
            readonly property real cardMaxW: width - btn - root.pad * 3
            // Turn and trip cards: compact like Android Auto's. Sized from the
            // screen's short side, but capped, so a tall screen (the Ford's
            // 1042x1080) doesn't blow them up.
            readonly property real navU: Math.min(root.unit, 760)
            readonly property real navPad: Math.round(navU * 0.02)
            readonly property real navRad: Math.round(navU * 0.028)

            Component {
                id: mapButton
                Rectangle {
                    id: mb
                    property string icon: ""
                    signal tapped()
                    width: mapUi.btn; height: width; radius: width / 2
                    color: mbArea.pressed ? "#2b323b" : root.chromeBtn
                    Loader {
                        anchors.centerIn: parent
                        width: parent.width * 0.5; height: width
                        sourceComponent: iconPainter
                        onLoaded: { item.name = mb.icon; item.col = root.chromeFg }
                    }
                    MouseArea { id: mbArea; anchors.fill: parent; onClicked: mb.tapped() }
                }
            }

            Column {
                id: mapButtons
                x: mapUi.colX; y: root.pad
                spacing: root.pad * 0.6
                // traffic toggle: shown only when a TomTom key is configured.
                // Flips the live traffic overlay on/off; the Controller persists it.
                Rectangle {
                    id: trafficBtn
                    visible: typeof carScreen !== "undefined" && carScreen && carScreen.trafficKey !== ""
                    property bool on: visible && carScreen.trafficEnabled
                    width: mapUi.btn; height: width; radius: width / 2
                    color: on ? root.accent : root.chromeBtn
                    Canvas {
                        anchors.centerIn: parent
                        width: parent.width * 0.42; height: parent.height * 0.54
                        renderStrategy: Canvas.Immediate; renderTarget: Canvas.Image; antialiasing: true
                        property bool on: trafficBtn.on
                        onOnChanged: requestPaint()
                        onPaint: {
                            var ctx = getContext("2d"); ctx.reset(); var w = width, h = height
                            ctx.strokeStyle = "white"
                            ctx.lineWidth = Math.max(1.5, w * 0.1)
                            ctx.strokeRect(w * 0.2, 0, w * 0.6, h) // light housing
                            var cx = w * 0.5, r = w * 0.12
                            var cols = trafficBtn.on ? ["#ff3b30", "#ffcc00", "#34c759"]
                                                     : [root.chromeDim, root.chromeDim, root.chromeDim]
                            for (var i = 0; i < 3; i++) {
                                ctx.beginPath(); ctx.fillStyle = cols[i]
                                ctx.arc(cx, h * (0.22 + i * 0.28), r, 0, 2 * Math.PI); ctx.fill()
                            }
                        }
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: if (typeof carScreen !== "undefined" && carScreen)
                                       carScreen.trafficEnabled = !carScreen.trafficEnabled
                    }
                }
                // compass: steps the map through north-up, heading-up (rotates
                // with the car) and 3D (heading-up, laid back); the needle
                // points to north on screen.
                Rectangle {
                    id: compassBtn
                    visible: root.navMap !== null
                    property real mapRot: (root.navMap && root.navMap.headingUp) ? -root.navMap._dispHeading : 0
                    width: mapUi.btn; height: width; radius: width / 2
                    color: root.chromeBtn
                    readonly property bool tilted: root.navMap !== null && root.navMap._tilted
                    Text {
                        visible: compassBtn.tilted
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: parent.height * 0.6
                        color: root.chromeFg; font.bold: true; font.pixelSize: Math.round(parent.height * 0.24)
                        text: "3D"
                    }
                    Canvas {
                        id: compassFace
                        anchors.centerIn: parent
                        anchors.verticalCenterOffset: compassBtn.tilted ? -parent.height * 0.14 : 0
                        scale: compassBtn.tilted ? 0.72 : 1
                        width: parent.width * 0.62; height: width
                        renderStrategy: Canvas.Immediate; renderTarget: Canvas.Image; antialiasing: true
                        rotation: compassBtn.mapRot
                        Behavior on rotation { RotationAnimation { duration: 220; direction: RotationAnimation.Shortest } }
                        onPaint: {
                            var ctx = getContext("2d"); ctx.reset()
                            var w = width, h = height, cx = w / 2, cy = h / 2
                            ctx.beginPath(); ctx.moveTo(cx, h * 0.06); ctx.lineTo(w * 0.7, cy); ctx.lineTo(w * 0.3, cy)
                            ctx.closePath(); ctx.fillStyle = "#ff4d42"; ctx.fill()
                            ctx.beginPath(); ctx.moveTo(cx, h * 0.94); ctx.lineTo(w * 0.7, cy); ctx.lineTo(w * 0.3, cy)
                            ctx.closePath(); ctx.fillStyle = "#e8edf2"; ctx.fill()
                        }
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: if (typeof carScreen !== "undefined" && carScreen) {
                            if (!carScreen.mapHeadingUp) carScreen.mapHeadingUp = true
                            else if (carScreen.mapTilt === false) carScreen.mapTilt = true
                            else { carScreen.mapTilt = false; carScreen.mapHeadingUp = false }
                        }
                    }
                }
                Loader {
                    visible: !root.navigating // the trip card has its own search button
                    sourceComponent: mapButton
                    onLoaded: { item.icon = "search"; item.tapped.connect(function() { root.searching = true; root.mapExpanded = true }) }
                }
            }

            // zoom: a pill of + and - at the bottom of the button column.
            Rectangle {
                id: zoomPill
                visible: root.navMap !== null
                x: mapUi.colX
                y: mapUi.height - height - root.pad
                width: mapUi.btn; height: width * 2; radius: width / 2
                color: root.chromeBtn
                Repeater {
                    model: [ "plus", "minus" ]
                    Item {
                        y: index * zoomPill.width
                        width: zoomPill.width; height: width
                        Loader {
                            anchors.centerIn: parent
                            width: parent.width * 0.46; height: width
                            sourceComponent: iconPainter
                            onLoaded: { item.name = modelData; item.col = root.chromeFg }
                        }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: if (root.navMap) root.navMap.zoomBy(index === 0 ? 1 : -1)
                        }
                    }
                }
                Rectangle { // divider
                    anchors.centerIn: parent
                    width: parent.width * 0.5; height: Math.max(1, Math.round(parent.width * 0.025))
                    color: "#3a424c"
                }
            }

            // search bar (shown when not navigating), beside the buttons
            Rectangle {
                visible: !root.navigating
                x: root.rhd ? mapUi.width - width - root.pad * 2 - mapUi.btn : mapUi.cardX
                y: root.pad
                width: Math.min(mapUi.cardMaxW, root.unit * 0.5)
                height: mapUi.btn
                radius: height / 2
                color: root.chrome
                Row {
                    anchors.left: parent.left; anchors.leftMargin: parent.height * 0.36
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: parent.height * 0.26
                    Loader {
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.parent.height * 0.46; height: width
                        sourceComponent: iconPainter
                        onLoaded: { item.name = "search"; item.col = root.chromeDim }
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        color: root.chromeDim; font.pixelSize: parent.parent.height * 0.34
                        text: "Where to?"
                    }
                }
                MouseArea { anchors.fill: parent; onClicked: { root.searching = true; root.mapExpanded = true } }
            }

            // current speed (bottom, far side): a round badge with the live GPS
            // speed. Hidden until we have a valid fix.
            Rectangle {
                id: speedBadge
                LayoutMirroring.enabled: root.rhd
                visible: root.navMap !== null && root.navMap.speedKmh >= 0
                anchors.right: parent.right; anchors.bottom: parent.bottom
                anchors.rightMargin: root.pad
                anchors.bottomMargin: root.pad + Math.max(16, root.unit * 0.03) // clear of the map credit
                width: Math.round(root.unit * 0.105); height: width; radius: width / 2
                // Over the posted limit: the badge turns red.
                readonly property bool speeding: root.navMap !== null && root.navMap.speedLimit > 0
                                                 && !root.navMap.speedLimitInferred
                                                 && root.navMap.speedKmh > root.navMap.speedLimit
                color: speeding ? "#e5392f" : root.chrome
                Column {
                    anchors.centerIn: parent; spacing: 0
                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: root.navMap ? root.navMap.speedKmh : 0
                        color: "white"
                        font.bold: true; font.pixelSize: Math.round(speedBadge.width * 0.38)
                    }
                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: "km/h"; color: speedBadge.speeding ? "#ffe1de" : root.chromeDim
                        font.pixelSize: Math.round(speedBadge.width * 0.17)
                    }
                }
            }

            // posted speed limit (beside the speedometer): a European-style round
            // sign, white with a red ring. Hidden when the road's limit is unknown.
            Rectangle {
                id: limitSign
                LayoutMirroring.enabled: root.rhd
                visible: speedBadge.visible && root.navMap.speedLimit > 0
                anchors.right: speedBadge.left; anchors.rightMargin: root.pad * 0.5
                anchors.verticalCenter: speedBadge.verticalCenter
                width: Math.round(speedBadge.width * 0.86); height: width; radius: width / 2
                // A country default for the road type (no limit tagged on it) gets a
                // thinner, paler ring: likely right, but not a posted sign.
                readonly property bool inferred: root.navMap !== null && root.navMap.speedLimitInferred
                color: "white"
                opacity: inferred ? 0.85 : 1
                border.width: Math.round(width * (inferred ? 0.07 : 0.12))
                border.color: inferred ? "#e8908a" : "#e5392f"
                Text {
                    anchors.centerIn: parent
                    text: root.navMap ? root.navMap.speedLimit : ""
                    color: limitSign.inferred ? "#555" : "#111"; font.bold: true
                    font.pixelSize: Math.round(limitSign.width * (text.length > 2 ? 0.34 : 0.42))
                }
            }

            // turn card (shown when navigating): a deep green card with the
            // maneuver arrow, the distance and the street to turn onto.
            Rectangle {
                id: turnCard
                visible: root.navigating
                x: root.rhd ? mapUi.width - width - root.pad * 2 - mapUi.btn : mapUi.cardX
                y: root.pad
                width: Math.min(mapUi.cardMaxW, Math.max(mapUi.navU * 0.36, turnStreet.implicitWidth + baseH * 1.3,
                                                         laneRow.width + baseH * 0.5))
                height: baseH + laneH
                // The arrow + distance + street part; the lane row (when the
                // route knows the lanes) sits above it, as in Android Auto.
                readonly property real baseH: Math.round(Math.max(root.touch * 1.5, mapUi.navU * 0.135))
                readonly property var lanes: root.navMap ? root.navMap.nextLanes : []
                // Worth showing only when it tells the driver something: two or
                // more lanes, not all of them right for this maneuver.
                readonly property bool showLanes: {
                    if (!lanes || lanes.length < 2) return false
                    for (var i = 0; i < lanes.length; i++) {
                        var on = false
                        for (var k = 0; k < lanes[i].length; k++) if (lanes[i][k].hl) on = true
                        if (!on) return true
                    }
                    return false
                }
                readonly property real laneH: showLanes ? Math.round(baseH * 0.5) : 0
                radius: mapUi.navRad
                color: root.turnGreen
                // "Turn right onto Main Street" -> "Main Street"; the arrow says the rest.
                readonly property string instr: root.navMap ? (root.navMap.nextInstruction || root.navMap.summary) : ""
                readonly property string street: {
                    // a motorway exit names itself: "Exit 8 · Airport"
                    if (root.navMap && root.navMap.nextRoad && root.navMap.nextInstruction)
                        return root.navMap.nextRoad
                    var m = /\b(?:onto|on|into|toward|towards)\s+(.+)$/.exec(instr)
                    return m ? m[1] : instr
                }
                Row {
                    id: laneRow
                    visible: turnCard.showLanes
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: Math.round(turnCard.laneH * 0.14)
                    spacing: Math.round(turnCard.baseH * 0.08)
                    Repeater {
                        model: turnCard.showLanes ? turnCard.lanes : []
                        Canvas {
                            width: Math.round(turnCard.laneH * 0.66); height: Math.round(turnCard.laneH * 0.72)
                            renderStrategy: Canvas.Immediate; renderTarget: Canvas.Image; antialiasing: true
                            property var arrows: modelData
                            onArrowsChanged: requestPaint()
                            onPaint: {
                                var ctx = getContext("2d"); ctx.reset()
                                // dimmed arrows first, the lane's route arrow on top
                                for (var pass = 0; pass < 2; pass++)
                                    for (var k = 0; k < arrows.length; k++)
                                        if (!!arrows[k].hl === (pass === 1))
                                            root.drawLaneArrow(ctx, width, height, arrows[k].shape,
                                                               arrows[k].hl ? "#ffffff" : "#59ffffff")
                            }
                        }
                    }
                }
                Rectangle {   // hairline between the lanes and the turn
                    visible: turnCard.showLanes
                    x: turnCard.baseH * 0.2; width: parent.width - x * 2
                    y: turnCard.laneH - 1; height: 1
                    color: "#33ffffff"
                }
                Canvas {
                    id: turnArrow
                    x: turnCard.baseH * 0.12
                    y: turnCard.laneH + (turnCard.baseH - height) / 2
                    width: turnCard.baseH * 0.7; height: width
                    renderStrategy: Canvas.Immediate; renderTarget: Canvas.Image; antialiasing: true
                    // QtLocation RouteManeuver.Direction: 2-5 right family, 8-11 left,
                    // 6/7 u-turn, 0/1 straight.
                    property int dir: root.navMap ? root.navMap.maneuverDir : 1
                    onDirChanged: requestPaint()
                    onPaint: {
                        var ctx = getContext("2d"); ctx.reset(); var w = width, h = height;
                        ctx.strokeStyle = "white"; ctx.fillStyle = "white";
                        ctx.lineWidth = Math.max(3, w * 0.11); ctx.lineJoin = "round"; ctx.lineCap = "round";
                        var right = dir >= 2 && dir <= 5, left = dir >= 8 && dir <= 11, uturn = dir === 6 || dir === 7;
                        if (uturn) {
                            ctx.beginPath(); ctx.moveTo(w * 0.64, h * 0.82); ctx.lineTo(w * 0.64, h * 0.46);
                            ctx.arc(w * 0.46, h * 0.46, w * 0.18, 0, Math.PI, true); ctx.lineTo(w * 0.28, h * 0.6); ctx.stroke();
                            ctx.beginPath(); ctx.moveTo(w * 0.28, h * 0.44); ctx.lineTo(w * 0.1, h * 0.6);
                            ctx.lineTo(w * 0.28, h * 0.76); ctx.closePath(); ctx.fill();
                        } else if (right || left) {
                            if (left) { ctx.translate(w, 0); ctx.scale(-1, 1); } // mirror for a left turn
                            ctx.beginPath(); ctx.moveTo(w * 0.3, h * 0.86); ctx.lineTo(w * 0.3, h * 0.5);
                            ctx.quadraticCurveTo(w * 0.3, h * 0.3, w * 0.58, h * 0.3); ctx.lineTo(w * 0.72, h * 0.3); ctx.stroke();
                            ctx.beginPath(); ctx.moveTo(w * 0.6, h * 0.12); ctx.lineTo(w * 0.86, h * 0.3);
                            ctx.lineTo(w * 0.6, h * 0.48); ctx.closePath(); ctx.fill();
                        } else {
                            ctx.beginPath(); ctx.moveTo(w * 0.5, h * 0.86); ctx.lineTo(w * 0.5, h * 0.3); ctx.stroke();
                            ctx.beginPath(); ctx.moveTo(w * 0.28, h * 0.42); ctx.lineTo(w * 0.5, h * 0.12);
                            ctx.lineTo(w * 0.72, h * 0.42); ctx.closePath(); ctx.fill();
                        }
                    }
                }
                Column {
                    id: turnText
                    x: turnArrow.x + turnArrow.width + turnCard.baseH * 0.1
                    y: turnCard.laneH + (turnCard.baseH - height) / 2
                    width: turnCard.width - x - turnCard.baseH * 0.2
                    spacing: turnCard.baseH * 0.02
                    Text {
                        color: "#d6f5e3"; font.pixelSize: Math.round(turnCard.baseH * 0.22)
                        text: root.navMap ? root.navMap.nextDistance : ""
                    }
                    Text {
                        id: turnStreet
                        width: parent.width; elide: Text.ElideRight
                        color: "white"; font.bold: true; font.pixelSize: Math.round(turnCard.baseH * 0.3)
                        text: turnCard.street
                    }
                }
            }

            // trip card (shown when navigating): time left in green, then
            // "distance · arrival · battery", and a row of route buttons.
            Rectangle {
                id: tripCard
                visible: root.navigating
                x: root.rhd ? mapUi.width - width - root.pad * 2 - mapUi.btn : mapUi.cardX
                y: mapUi.height - height - root.pad
                width: Math.min(mapUi.cardMaxW - (speedBadge.visible ? speedBadge.width * 2 + root.pad : 0),
                                Math.max(tripBtns.width + mapUi.navPad * 1.6, tripInfo.implicitWidth + mapUi.navPad * 2.4))
                height: tripInfo.height + tripBtns.height + mapUi.navPad * 2.1
                radius: mapUi.navRad
                color: root.chrome
                // Traffic delay on the rest of the route (TomTom routing): the
                // time left turns amber from 3 minutes of it, red from 10.
                readonly property int delayMin: root.navMap && root.navMap.trafficDelayS
                                                ? Math.round(root.navMap.trafficDelayS / 60) : 0
                readonly property color timeColor: delayMin >= 10 ? "#ff6b5e" : (delayMin >= 3 ? "#ffb340" : root.etaGreen)
                Column {
                    id: tripInfo
                    x: mapUi.navPad * 1.2; y: mapUi.navPad * 0.8
                    spacing: 0
                    Row {
                        spacing: mapUi.navPad * 0.6
                        Text {
                            id: tripTime
                            color: tripCard.timeColor; font.pixelSize: Math.round(mapUi.navU * 0.05); font.bold: true
                            // remaining travel time, from the live summary ("12 km · 18 min")
                            text: {
                                if (!root.navMap || !root.navMap.summary) return "--"
                                var p = root.navMap.summary.split("·")
                                return p.length > 1 ? p[1].trim() : root.navMap.summary
                            }
                        }
                        Text {
                            visible: tripCard.delayMin >= 1
                            anchors.baseline: tripTime.baseline
                            color: tripCard.timeColor; font.pixelSize: Math.round(mapUi.navU * 0.03)
                            text: tripCard.delayMin + " min delay"
                        }
                    }
                    Row {
                        spacing: mapUi.navPad * 0.4
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            color: root.chromeFg; font.pixelSize: Math.round(mapUi.navU * 0.03)
                            text: {
                                if (!root.navMap) return ""
                                var p = root.navMap.summary ? root.navMap.summary.split("·") : []
                                var dist = p.length > 0 ? p[0].trim() : ""
                                return dist + (root.navMap.etaText ? "  ·  " + root.navMap.etaText : "")
                                       + (battRow.visible ? "  ·" : "")
                            }
                        }
                        // battery charge at arrival (electric cars, when the head
                        // unit reports the car's energy).
                        Row {
                            id: battRow
                            visible: root.navMap && root.navMap.evArrivalPct >= 0
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: mapUi.navPad * 0.25
                            property int pct: root.navMap ? root.navMap.evArrivalPct : 0
                            property color battColor: pct <= 10 ? "#ff3b30" : (pct <= 20 ? "#ffcc00" : "#34c759")
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                color: root.chromeFg; font.pixelSize: Math.round(mapUi.navU * 0.03)
                                text: parent.pct + "%"
                            }
                            Canvas {
                                anchors.verticalCenter: parent.verticalCenter
                                width: Math.round(mapUi.navU * 0.018); height: Math.round(mapUi.navU * 0.033)
                                renderStrategy: Canvas.Immediate; renderTarget: Canvas.Image; antialiasing: true
                                property int pct: parent.pct
                                property color col: parent.battColor
                                onPctChanged: requestPaint()
                                onColChanged: requestPaint()
                                onPaint: {  // an upright battery, filled from the bottom
                                    var ctx = getContext("2d"); ctx.reset()
                                    var w = width, h = height, lw = Math.max(1, w * 0.12), top = h * 0.12
                                    ctx.fillStyle = root.chromeDim; ctx.fillRect(w * 0.3, 0, w * 0.4, top)
                                    ctx.strokeStyle = root.chromeDim; ctx.lineWidth = lw
                                    ctx.strokeRect(lw / 2, top + lw / 2, w - lw, h - top - lw)
                                    var inner = (h - top - lw * 3) * Math.max(0, Math.min(1, pct / 100))
                                    ctx.fillStyle = col
                                    ctx.fillRect(lw * 1.5, h - lw * 1.5 - inner, w - lw * 3, inner)
                                }
                            }
                        }
                    }
                }
                Row {
                    id: tripBtns
                    x: mapUi.navPad * 0.8
                    y: tripInfo.y + tripInfo.height + mapUi.navPad * 0.5
                    spacing: mapUi.navPad * 0.5
                    Repeater {
                        // end the route, add a stop / change it, find chargers
                        model: [ "close", "search", "bolt" ]
                        Rectangle {
                            width: Math.round(height * 1.4)
                            height: Math.round(Math.max(root.touch, mapUi.navU * 0.064))
                            radius: height / 2
                            color: tbArea.pressed ? "#3a434e" : (index === 0 ? "#2a3139" : "transparent")
                            Loader {
                                anchors.centerIn: parent
                                width: parent.height * 0.56; height: width
                                sourceComponent: iconPainter
                                onLoaded: { item.name = modelData; item.col = root.chromeFg }
                            }
                            MouseArea {
                                id: tbArea
                                anchors.fill: parent
                                onClicked: {
                                    if (modelData === "close") { if (root.navMap) root.navMap.clearRoute() }
                                    else if (modelData === "search") { root.searching = true; root.mapExpanded = true }
                                    else root.openChargers()
                                }
                            }
                        }
                    }
                }
            }

            // Low battery at arrival (EV, <= 10%): a red pill above the trip card
            // that opens nearby charging stations.
            Rectangle {
                id: lowBattCard
                readonly property int pct: root.navMap ? root.navMap.evArrivalPct : -1
                visible: root.navigating && pct >= 0 && pct <= 10 && !(root.navMap && root.navMap.finalDest)
                x: tripCard.x; y: tripCard.y - height - root.pad * 0.5
                height: Math.round(Math.max(root.touch, mapUi.navU * 0.064))
                width: lowBattRow.width + height * 0.7
                radius: height / 2
                color: lowBattArea.pressed ? "#c62d24" : "#e5392f"
                Row {
                    id: lowBattRow
                    anchors.centerIn: parent
                    spacing: lowBattCard.height * 0.15
                    Loader {
                        anchors.verticalCenter: parent.verticalCenter
                        width: lowBattCard.height * 0.62; height: width
                        sourceComponent: iconPainter
                        onLoaded: { item.name = "bolt"; item.col = "white" }
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        color: "white"; font.bold: true; font.pixelSize: lowBattCard.height * 0.36
                        text: "Arriving with " + lowBattCard.pct + "%"
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        color: "#ffe1de"; font.pixelSize: lowBattCard.height * 0.32
                        text: "·  Find chargers"
                    }
                }
                MouseArea { id: lowBattArea; anchors.fill: parent; onClicked: root.openChargers() }
            }

            // A faster route turned up (TomTom routing): a tap takes it, the
            // cross turns it down. It goes away by itself before its turn-off.
            Rectangle {
                id: fasterCard
                readonly property var offer: root.navMap ? root.navMap.fasterRoute : null
                visible: root.navigating && !!offer
                x: tripCard.x
                y: (lowBattCard.visible ? lowBattCard.y : (stopCard.visible ? stopCard.y : tripCard.y))
                   - height - root.pad * 0.5
                height: Math.round(Math.max(root.touch, mapUi.navU * 0.064))
                width: Math.min(fasterRow.width + height * 1.45, mapUi.cardMaxW)
                radius: height / 2
                color: fasterArea.pressed ? "#1457b8" : "#1a6fe0"
                MouseArea { id: fasterArea; anchors.fill: parent; onClicked: root.navMap.takeFasterRoute() }
                Row {
                    id: fasterRow
                    x: fasterCard.height * 0.4
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: fasterCard.height * 0.15
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        color: "white"; font.bold: true; font.pixelSize: fasterCard.height * 0.36
                        text: "Faster route"
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        color: "#dbe8ff"; font.pixelSize: fasterCard.height * 0.32
                        text: "·  saves " + (fasterCard.offer ? Math.max(1, Math.round(fasterCard.offer.saveS / 60)) : 0) + " min"
                    }
                }
                Item {
                    anchors.right: parent.right
                    width: parent.height; height: parent.height
                    Loader {
                        anchors.centerIn: parent
                        width: parent.height * 0.4; height: width
                        sourceComponent: iconPainter
                        onLoaded: { item.name = "close"; item.col = "white" }
                    }
                    MouseArea { anchors.fill: parent; onClicked: root.navMap.dismissFasterRoute() }
                }
            }

            // Heading to a charging stop: say where the trip continues afterwards.
            Rectangle {
                id: stopCard
                visible: root.navigating && root.navMap !== null && !!root.navMap.finalDest
                x: tripCard.x; y: tripCard.y - height - root.pad * 0.5
                height: Math.round(Math.max(root.touch, mapUi.navU * 0.064))
                width: Math.min(stopRow.width + height * 0.7, mapUi.cardMaxW)
                radius: height / 2
                color: root.turnGreen
                Row {
                    id: stopRow
                    anchors.centerIn: parent
                    spacing: stopCard.height * 0.15
                    Loader {
                        anchors.verticalCenter: parent.verticalCenter
                        width: stopCard.height * 0.62; height: width
                        sourceComponent: iconPainter
                        onLoaded: { item.name = "bolt"; item.col = "white" }
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        color: "white"; font.pixelSize: stopCard.height * 0.34
                        text: "Charging stop  ·  then "
                              + (root.navMap && root.navMap.finalDest ? root.splitLabel(root.navMap.finalDest.label).title : "")
                    }
                }
            }

            // After a charging stop: one tap continues to the original destination.
            Rectangle {
                id: resumeCard
                visible: !root.navigating && root.navMap !== null && !!root.navMap.resumeDest
                x: root.rhd ? mapUi.width - width - root.pad * 2 - mapUi.btn : mapUi.cardX
                y: mapUi.height - height - root.pad
                height: Math.round(root.unit * 0.13)
                width: Math.min(resumeRow.width + height * 0.5, mapUi.cardMaxW)
                radius: root.rad
                color: resumeArea.pressed ? Qt.darker(root.turnGreen, 1.15) : root.turnGreen
                MouseArea { id: resumeArea; anchors.fill: parent; onClicked: root.navMap.resumeTrip() }
                Row {
                    id: resumeRow
                    anchors.centerIn: parent
                    spacing: resumeCard.height * 0.25
                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        Text {
                            color: "white"; font.bold: true; font.pixelSize: resumeCard.height * 0.28
                            text: "Continue to " + (root.navMap && root.navMap.resumeDest
                                                    ? root.splitLabel(root.navMap.resumeDest.label).title : "")
                        }
                        Text {
                            color: "#d6f5e3"; font.pixelSize: resumeCard.height * 0.19
                            text: "After charging · tap to start"
                        }
                    }
                    Rectangle {   // dismiss
                        anchors.verticalCenter: parent.verticalCenter
                        width: resumeCard.height * 0.56; height: width; radius: width / 2
                        color: "#33ffffff"
                        Loader {
                            anchors.centerIn: parent
                            width: parent.width * 0.56; height: width
                            sourceComponent: iconPainter
                            onLoaded: { item.name = "close"; item.col = "white" }
                        }
                        MouseArea { anchors.fill: parent; onClicked: root.navMap.resumeDest = null }
                    }
                }
            }
        }
    }

    // ----------------------------------------------------------- now playing
    // A dark card: the album art fills it (fading into the card at the
    // bottom) under the title, a progress wave and the buttons. A tall column
    // in landscape; in portrait, and as the bar under a full-screen map, a
    // strip with the art as a square at its start.
    Rectangle {
        id: mediaPane
        visible: root.onDash
        x: root.mapExpanded ? root.sx : root.medX
        y: root.mapExpanded ? root.sy + root.sh - root.minibarH : root.medY
        width: root.mapExpanded ? root.sw : root.medW
        height: root.mapExpanded ? root.minibarH : root.medH
        radius: root.rad
        color: root.chrome
        clip: true
        Behavior on x { NumberAnimation { duration: 220; easing.type: Easing.InOutQuad } }
        Behavior on y { NumberAnimation { duration: 220; easing.type: Easing.InOutQuad } }
        Behavior on width { NumberAnimation { duration: 220; easing.type: Easing.InOutQuad } }
        Behavior on height { NumberAnimation { duration: 220; easing.type: Easing.InOutQuad } }

        readonly property bool strip: width > height * 1.4
        // Sizes scale off the card's short edge, so nothing overflows.
        readonly property real uh: strip ? height : width
        readonly property real m: Math.round(root.pad * 1.1)
        // Real playback position from the MPRIS backend (0..1); 0 when no player
        // or the player reports no track length.
        readonly property real progress: root.hasMedia ? Math.max(0, Math.min(1, root.mediaSrc.progress)) : 0
        readonly property string artSrc: (root.hasMedia && (root.mediaSrc.artUrl.indexOf("file:") === 0
                                          || root.mediaSrc.artUrl.indexOf("http") === 0)) ? root.mediaSrc.artUrl : ""
        readonly property bool hasArt: artImg.status === Image.Ready

        // In expanded view, tapping the bar (anywhere but the buttons, which
        // have their own MouseAreas on top) returns to split view.
        MouseArea {
            anchors.fill: parent
            enabled: root.mapExpanded
            onClicked: root.mapExpanded = false
        }

        // --- the art: whole card (column) or a rounded square (strip) ---
        Item {
            id: art
            // Rounded like the card (column) or a tile (strip): clip only cuts
            // square, so the art is masked to a rounded rectangle.
            readonly property real r: mediaPane.strip ? root.rad * 0.7 : mediaPane.radius
            layer.enabled: true
            layer.effect: OpacityMask {
                maskSource: Rectangle { width: art.width; height: art.height; radius: art.r }
            }
            x: mediaPane.strip ? mediaPane.m * 0.7 : 0
            y: mediaPane.strip ? mediaPane.m * 0.7 : 0
            width: mediaPane.strip ? mediaPane.height - mediaPane.m * 1.4 : mediaPane.width
            height: mediaPane.strip ? width : mediaPane.height * 0.78
            // No cover: a colour wash (with a player) or a quiet note (without).
            Rectangle {
                anchors.fill: parent
                gradient: Gradient {
                    GradientStop { position: 0.0; color: root.hasMedia ? "#1e5f74" : "#1a1f25" }
                    GradientStop { position: 1.0; color: root.hasMedia ? "#3b2a6b" : "#14181d" }
                }
                visible: !mediaPane.hasArt
                Loader {
                    id: artIcon
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: mediaPane.strip ? (parent.height - height) / 2 : parent.height * 0.22
                    width: Math.min(parent.width, parent.height) * (mediaPane.strip ? 0.46 : 0.3); height: width
                    sourceComponent: iconPainter
                    onLoaded: item.name = "media"
                }
                Binding { target: artIcon.item; property: "col"; value: root.hasMedia ? "#d8f6ff" : "#5d6773" }
            }
            Image {
                id: artImg
                anchors.fill: parent
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                source: mediaPane.artSrc
                visible: status === Image.Ready
            }
            // column: fade the art into the card behind the title and buttons
            Rectangle {
                visible: !mediaPane.strip
                anchors.fill: parent
                gradient: Gradient {
                    GradientStop { position: 0.0; color: "#00000000" }
                    GradientStop { position: 0.45; color: "#140e1114" }
                    GradientStop { position: 0.85; color: "#e60e1114" }
                    GradientStop { position: 1.0; color: "#0e1114" }
                }
            }
            // Tap the artwork to open the play queue (track list) of the current
            // player, so a passenger can jump to any song in it.
            // Only players that can list their queue (MPRIS TrackList); the
            // Android Spotify app can't, through Jolla's bridge.
            MouseArea {
                anchors.fill: parent
                enabled: root.hasMedia && !!root.mediaSrc.hasTrackList && !root.mapExpanded
                onClicked: { root.mediaSrc.refreshQueue(); root.showQueue = true }
            }
            // "list" hint badge in a corner so it reads as tappable.
            Rectangle {
                visible: root.hasMedia && !!root.mediaSrc.hasTrackList && !mediaPane.strip
                anchors.right: parent.right; anchors.top: parent.top
                anchors.margins: mediaPane.m
                width: Math.round(mediaPane.uh * 0.11); height: width; radius: width / 2
                color: "#99000000"
                Column {
                    anchors.centerIn: parent; spacing: Math.max(1, parent.height * 0.1)
                    Repeater {
                        model: 3
                        Rectangle { width: parent.parent.width * 0.44; height: Math.max(1.5, parent.parent.height * 0.08)
                                    radius: height / 2; color: "white" }
                    }
                }
            }
        }

        // --- the buttons: a big play/pause pill with prev / next ---
        Item {
            id: controls
            visible: root.hasMedia // nothing to control without a music player
            readonly property real btnH: mediaPane.strip
                                         ? Math.max(root.touch, Math.min(mediaPane.height * 0.46, root.unit * 0.1))
                                         : Math.max(root.touch, mediaPane.uh * 0.17)
            readonly property real pillW: mediaPane.strip ? btnH * 1.7 : (mediaPane.width - mediaPane.m * 2) * 0.42
            width: mediaPane.strip ? pillW + btnH * 2.4 : mediaPane.width - mediaPane.m * 2
            height: btnH
            x: mediaPane.strip ? mediaPane.width - width - mediaPane.m : mediaPane.m
            y: mediaPane.strip ? (mediaPane.height - height) / 2 : mediaPane.height - height - mediaPane.m
            // strip: prev, play, next; column: play, prev, next (play nearest the driver)
            Rectangle {
                id: playPill
                x: mediaPane.strip ? (controls.width - width) / 2 : 0
                width: controls.pillW; height: controls.btnH; radius: height / 2
                color: playArea.pressed ? Qt.darker(root.playCyan, 1.2) : root.playCyan
                Loader {
                    id: playIcon
                    anchors.centerIn: parent
                    width: parent.height * 0.62; height: width
                    sourceComponent: iconPainter
                    onLoaded: item.col = "#062029"
                }
                Binding { target: playIcon.item; property: "name"; value: root.playing ? "pause" : "play" }
                MouseArea { id: playArea; anchors.fill: parent; onClicked: root.mediaSrc.playPause() }
            }
            Repeater {
                model: [ "prev", "next" ]
                Item {
                    width: controls.btnH * 1.1; height: controls.btnH
                    x: mediaPane.strip ? (index === 0 ? 0 : controls.width - width)
                                       : playPill.width + (controls.width - playPill.width) * (index === 0 ? 0.25 : 0.75) - width / 2
                    Rectangle {
                        anchors.fill: parent; radius: height / 2
                        color: skipArea.pressed ? "#2b323b" : "transparent"
                    }
                    Loader {
                        anchors.centerIn: parent
                        width: parent.height * 0.58; height: width
                        sourceComponent: iconPainter
                        onLoaded: { item.name = modelData; item.col = root.chromeFg }
                    }
                    MouseArea {
                        id: skipArea
                        anchors.fill: parent
                        onClicked: if (modelData === "next") root.mediaSrc.next(); else root.mediaSrc.previous()
                    }
                }
            }
        }

        // --- progress: a wave over the played part while playing ---
        Item {
            id: progressBar
            visible: root.hasMedia
            x: mediaPane.strip ? info.x : mediaPane.m
            width: mediaPane.strip ? info.width : mediaPane.width - mediaPane.m * 2
            height: Math.max(8, Math.round(mediaPane.uh * (mediaPane.strip ? 0.08 : 0.04)))
            y: mediaPane.strip ? info.y + info.height + mediaPane.uh * 0.04
                               : controls.y - height - mediaPane.m * 0.9
            Rectangle { // the rest of the track
                x: parent.width * mediaPane.progress; width: parent.width - x
                anchors.verticalCenter: parent.verticalCenter
                height: Math.max(2, Math.round(parent.height * 0.22)); radius: height / 2
                color: "#4a535e"
            }
            Canvas {
                id: wave
                width: Math.max(1, parent.width * mediaPane.progress); height: parent.height
                renderStrategy: Canvas.Immediate; renderTarget: Canvas.Image; antialiasing: true
                property bool playing: root.playing
                onPlayingChanged: requestPaint()
                onWidthChanged: requestPaint()
                onPaint: {
                    var ctx = getContext("2d"); ctx.reset()
                    var w = width, h = height, lw = Math.max(2, h * 0.24)
                    ctx.strokeStyle = root.playCyan; ctx.lineWidth = lw; ctx.lineCap = "round"
                    ctx.beginPath()
                    var amp = playing ? (h - lw) / 2 : 0, period = h * 2.6
                    for (var x = lw / 2; x <= w - lw / 2; x += 2) {
                        var y = h / 2 + amp * Math.sin(x / period * 2 * Math.PI)
                        if (x <= lw / 2) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                    }
                    ctx.stroke()
                }
            }
        }

        // --- title / artist ---
        Column {
            id: info
            x: mediaPane.strip ? art.x + art.width + mediaPane.m : mediaPane.m
            width: mediaPane.strip ? (root.hasMedia ? controls.x : mediaPane.width) - x - mediaPane.m
                                   : mediaPane.width - mediaPane.m * 2
            y: mediaPane.strip ? (mediaPane.height - height - (root.hasMedia ? progressBar.height + mediaPane.uh * 0.04 : 0)) / 2
                               : (root.hasMedia ? progressBar.y - height - mediaPane.m * 0.8
                                                : art.height * 0.62)
            spacing: mediaPane.uh * 0.012
            Text {
                visible: root.hasMedia
                width: parent.width; elide: Text.ElideRight
                color: root.chromeFg; font.bold: true
                font.pixelSize: Math.round(mediaPane.strip ? mediaPane.height * 0.2 : mediaPane.uh * 0.085)
                text: root.hasMedia ? (root.mediaSrc.title !== "" ? root.mediaSrc.title : "Unknown track") : ""
            }
            Text {
                width: parent.width; elide: Text.ElideRight
                horizontalAlignment: !root.hasMedia && !mediaPane.strip ? Text.AlignHCenter : Text.AlignLeft
                color: root.chromeDim
                font.pixelSize: Math.round(mediaPane.strip ? mediaPane.height * 0.15 : mediaPane.uh * 0.06)
                // Without a music player the card stays empty but for this line.
                text: root.hasMedia ? (root.mediaSrc.artist + (root.mediaSrc.album !== "" ? " · " + root.mediaSrc.album : ""))
                                    : qsTr("No music player open")
            }
        }
    }

    // ----------------------------------------------------------------- apps
    // A scrollable grid of installed apps; tapping one launches it on the phone.
    Rectangle {
        id: appsView
        visible: root.activeApp === "apps"
        x: root.sx; y: root.sy; width: root.sw; height: root.sh
        radius: root.rad
        color: root.surface
        clip: true

        Text {
            id: appsTitle
            x: root.pad * 1.3; y: root.pad
            color: root.fg; font.bold: true; font.pixelSize: root.unit * 0.05
            text: "Apps"
        }
        Flickable {
            anchors.fill: parent
            anchors.topMargin: appsTitle.y + appsTitle.height + root.pad
            anchors.margins: root.pad
            contentHeight: flow.height
            clip: true
            Flow {
                id: flow
                width: parent.width
                spacing: root.pad
                Repeater {
                    model: (typeof appList !== "undefined" && appList) ? appList.apps : []
                    Rectangle {
                        width: Math.round((flow.width - root.pad * 2) / 3)
                        height: root.unit * 0.14
                        radius: root.rad * 0.8
                        color: tileArea.pressed ? root.accent : root.surface2
                        Text {
                            anchors.centerIn: parent
                            width: parent.width - root.pad
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight
                            color: tileArea.pressed ? "white" : root.fg
                            font.pixelSize: root.unit * 0.03
                            text: modelData.name + (modelData.android ? "  ·  Android" : "")
                        }
                        MouseArea {
                            id: tileArea
                            anchors.fill: parent
                            onClicked: if (typeof appList !== "undefined" && appList) appList.launch(modelData.id)
                        }
                    }
                }
            }
        }
        Text {
            visible: !(typeof appList !== "undefined" && appList) || appList.apps.length === 0
            anchors.centerIn: parent
            color: root.dim; font.pixelSize: root.unit * 0.035
            text: "No apps found"
        }
    }

    // ---------------------------------------------------------- entertainment
    // Games for a parked car (GameScreen.qml). A running game gets the whole
    // content box; DoomGame pauses it whenever this pane isn't showing.
    onActiveAppChanged: if (typeof games !== "undefined" && games) games.setShown(root.activeApp === "games")
    Loader {
        id: gamesView
        readonly property bool full: typeof games !== "undefined" && !!games && games.running
        active: root.activeApp === "games"
        visible: active
        x: full ? root.cx : root.sx
        y: full ? 0 : root.sy
        width: full ? root.cw : root.sw
        height: full ? root.ch : root.sh
        // ui as an initial property: the pane never sees it undefined.
        Component.onCompleted: setSource(Qt.resolvedUrl("GameScreen.qml"), { ui: root })
        onStatusChanged: if (status === Loader.Error) root.mlog("games pane failed to load")
    }

    // Bring the phone pane forward when a call starts or arrives.
    Connections {
        target: (typeof phone !== "undefined") ? phone : null
        onCallChanged: if (phone && phone.hasCall) root.activeApp = "phone"
    }

    // ------------------------------------------------------------- settings
    // Car-side settings, big touch targets. Values live on carScreen (the
    // Controller saves them): driving side mirrors the layout, theme forces
    // day/night or follows the car's light sensor.
    Rectangle {
        id: settingsView
        visible: root.activeApp === "settings"
        x: root.sx; y: root.sy; width: root.sw; height: root.sh
        radius: root.rad
        color: root.surface
        clip: true

        readonly property bool ok: typeof carScreen !== "undefined" && !!carScreen
        function current(key) {
            if (!ok) return ""
            if (key === "side") return carScreen.rightHandDrive ? "rhd" : "lhd"
            return carScreen.themeMode
        }
        function pick(key, v) {
            if (!ok) return
            if (key === "side") carScreen.rightHandDrive = (v === "rhd")
            else carScreen.themeMode = v
        }

        Text {
            id: settingsTitle
            x: root.pad * 1.3; y: root.pad
            color: root.fg; font.bold: true; font.pixelSize: root.unit * 0.05
            text: "Settings"
        }
        // Which build is running, for bug reports from the car.
        Text {
            anchors.right: parent.right
            anchors.rightMargin: root.pad * 1.3
            anchors.baseline: settingsTitle.baseline
            width: parent.width - settingsTitle.x - settingsTitle.width - root.pad * 3
            horizontalAlignment: Text.AlignRight
            elide: Text.ElideMiddle
            color: root.dim; font.pixelSize: root.unit * 0.028
            text: settingsView.ok && carScreen.appVersion ? "Carfish " + carScreen.appVersion : ""
        }
        Flickable {
            anchors.fill: parent
            anchors.topMargin: settingsTitle.y + settingsTitle.height + root.pad
            anchors.leftMargin: root.pad * 1.3; anchors.rightMargin: root.pad * 1.3
            anchors.bottomMargin: root.pad
            contentHeight: settingsFlow.height
            clip: true
            // Wide screens: general settings left, Ambient lights right, so
            // nothing needs scrolling; narrow ones stack them.
            Flow {
                id: settingsFlow
                width: parent.width
                spacing: root.pad * 2
                readonly property bool twoCols: ledSection.have && settingsView.width > settingsView.height * 1.3
            Column {
                id: settingsCol
                width: settingsFlow.twoCols ? (settingsFlow.width - settingsFlow.spacing) / 2 : settingsFlow.width
                spacing: root.pad * 1.6
                Repeater {
                    model: [
                        { key: "side", title: "Driving side",
                          sub: "Puts the menu and map buttons on the driver's side",
                          opts: [ { v: "lhd", label: "Left-hand drive" },
                                  { v: "rhd", label: "Right-hand drive" } ] },
                        { key: "theme", title: "Day / night",
                          sub: "Auto follows the car's light sensor",
                          opts: [ { v: "auto", label: "Auto" },
                                  { v: "day", label: "Day" },
                                  { v: "night", label: "Night" } ] }
                    ]
                    Column {
                        width: settingsCol.width
                        spacing: root.pad * 0.6
                        readonly property var sec: modelData
                        Text {
                            color: root.fg; font.bold: true
                            font.pixelSize: root.unit * 0.04
                            text: sec.title
                        }
                        Text {
                            width: parent.width
                            color: root.dim; font.pixelSize: root.unit * 0.03
                            wrapMode: Text.WordWrap
                            text: sec.sub + (sec.key === "theme" && settingsView.current("theme") === "auto"
                                             ? " (now " + (root.night ? "night" : "day") + ")" : "")
                        }
                        // segmented control
                        Rectangle {
                            width: Math.min(parent.width, root.unit * 1.1)
                            height: Math.round(root.unit * 0.1)
                            radius: height / 2
                            color: root.surface2
                            Row {
                                id: seg
                                anchors.fill: parent
                                anchors.margins: Math.round(parent.height * 0.08)
                                Repeater {
                                    model: sec.opts
                                    Rectangle {
                                        readonly property bool on: settingsView.current(sec.key) === modelData.v
                                        width: seg.width / sec.opts.length
                                        height: seg.height
                                        radius: height / 2
                                        color: on ? root.accent : "transparent"
                                        Text {
                                            anchors.centerIn: parent
                                            width: parent.width - root.pad
                                            horizontalAlignment: Text.AlignHCenter
                                            elide: Text.ElideRight
                                            color: parent.on ? "white" : root.fg
                                            font.bold: parent.on
                                            font.pixelSize: root.unit * 0.034
                                            text: modelData.label
                                        }
                                        MouseArea {
                                            anchors.fill: parent
                                            onClicked: settingsView.pick(sec.key, modelData.v)
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
                // Ambient lights: only when a Bluetooth LED kit (LEDCAR-/LEDBLE-)
                // was found nearby during this session. Static colour,
                // brightness and on/off; the kit reports nothing back, so the
                // controls show the last values set from here.
                Column {
                    id: ledSection
                    readonly property bool have: typeof leds !== "undefined" && !!leds && leds.found
                    readonly property bool live: have && leds.state === "connected"
                    visible: have
                    width: settingsCol.width
                    spacing: root.pad * 0.6
                    readonly property real barW: Math.min(width, root.unit * 1.1)
                    readonly property real barH: Math.round(root.unit * 0.075)

                    Text {
                        color: root.fg; font.bold: true
                        font.pixelSize: root.unit * 0.04
                        text: "Ambient lights"
                    }
                    Text {
                        width: parent.width
                        color: root.dim; font.pixelSize: root.unit * 0.03
                        elide: Text.ElideRight
                        text: !ledSection.have ? "" : leds.name + " · "
                              + (leds.state === "connected" ? "connected"
                                 : leds.state === "connecting" ? "connecting…" : "not connected")
                    }
                    // Off / On
                    Rectangle {
                        width: ledSection.barW * 0.5
                        height: Math.round(root.unit * 0.1)
                        radius: height / 2
                        color: root.surface2
                        Row {
                            id: ledPower
                            anchors.fill: parent
                            anchors.margins: Math.round(parent.height * 0.08)
                            Repeater {
                                model: [ { v: false, label: "Off" }, { v: true, label: "On" } ]
                                Rectangle {
                                    readonly property bool sel: ledSection.have && leds.on === modelData.v
                                    width: ledPower.width / 2; height: ledPower.height
                                    radius: height / 2
                                    color: sel ? root.accent : "transparent"
                                    Text {
                                        anchors.centerIn: parent
                                        color: parent.sel ? "white" : root.fg
                                        font.bold: parent.sel
                                        font.pixelSize: root.unit * 0.034
                                        text: modelData.label
                                    }
                                    MouseArea { anchors.fill: parent; onClicked: leds.setOn(modelData.v) }
                                }
                            }
                        }
                    }
                    // preset colours
                    Flow {
                        width: ledSection.barW
                        spacing: root.pad * 0.8
                        Repeater {
                            model: [ "#ff0000", "#ff7a00", "#ffd400", "#00e04b", "#00d5ff",
                                     "#0050ff", "#8a2be2", "#ff2d95", "#ffffff" ]
                            Rectangle {
                                readonly property bool sel: ledSection.have
                                                            && String(leds.color).toLowerCase() === modelData
                                width: Math.round(root.unit * 0.085); height: width; radius: width / 2
                                color: modelData
                                border.width: sel ? Math.round(width * 0.1) : 1
                                border.color: sel ? root.fg : root.dim
                                MouseArea { anchors.fill: parent; onClicked: leds.setColor(modelData) }
                            }
                        }
                    }
                    // any hue: drag along the rainbow
                    Item {
                        width: ledSection.barW; height: ledSection.barH
                        Canvas {
                            anchors.fill: parent
                            renderStrategy: Canvas.Immediate; renderTarget: Canvas.Image; antialiasing: true
                            onWidthChanged: requestPaint()
                            onPaint: {
                                var ctx = getContext("2d"); ctx.reset()
                                var g = ctx.createLinearGradient(0, 0, width, 0)
                                for (var i = 0; i <= 6; i++)
                                    g.addColorStop(i / 6, Qt.hsla(i / 6, 1, 0.5, 1))
                                ctx.fillStyle = g
                                var r = height / 2
                                ctx.beginPath()
                                ctx.arc(r, r, r, Math.PI / 2, Math.PI * 1.5)
                                ctx.lineTo(width - r, 0)
                                ctx.arc(width - r, r, r, Math.PI * 1.5, Math.PI / 2)
                                ctx.closePath()
                                ctx.fill()
                            }
                        }
                        Rectangle { // marker at the current hue (hidden for white)
                            visible: ledSection.have && leds.color.hslSaturation > 0.2
                            width: parent.height * 1.1; height: width; radius: width / 2
                            anchors.verticalCenter: parent.verticalCenter
                            x: Math.max(0, Math.min(parent.width - width,
                                   (ledSection.have ? leds.color.hslHue : 0) * parent.width - width / 2))
                            color: ledSection.have ? leds.color : "white"
                            border.width: Math.max(2, Math.round(width * 0.12)); border.color: "white"
                        }
                        MouseArea {
                            anchors.fill: parent
                            function pickAt(mx) {
                                var h = Math.max(0, Math.min(0.999, mx / width))
                                leds.setColor(Qt.hsla(h, 1, 0.5, 1))
                            }
                            onPressed: pickAt(mouse.x)
                            onPositionChanged: pickAt(mouse.x)
                        }
                    }
                    // brightness
                    Text {
                        color: root.dim; font.pixelSize: root.unit * 0.03
                        text: "Brightness " + (ledSection.have ? leds.brightness : 0) + "%"
                    }
                    Rectangle {
                        width: ledSection.barW; height: ledSection.barH
                        radius: height / 2
                        color: root.surface2
                        Rectangle {
                            width: Math.max(parent.height, parent.width * (ledSection.have ? leds.brightness : 0) / 100)
                            height: parent.height; radius: height / 2
                            color: root.accent
                        }
                        MouseArea {
                            anchors.fill: parent
                            function setAt(mx) {
                                leds.setBrightness(Math.round(Math.max(1, Math.min(100, mx / width * 100))))
                            }
                            onPressed: setAt(mouse.x)
                            onPositionChanged: setAt(mouse.x)
                        }
                    }
                }
            }
        }
    }

    // ---------------------------------------------------------------- phone
    // Dialer: recent calls, contacts (searchable) and a keypad. Tapping an entry
    // places a call through the phone; its audio rides the car's Bluetooth
    // hands-free. The backend is the "phone" context property (PhoneManager).
    Rectangle {
        id: phoneView
        visible: root.activeApp === "phone"
        x: root.sx; y: root.sy; width: root.sw; height: root.sh
        radius: root.rad
        color: root.surface
        clip: true

        readonly property var ph: (typeof phone !== "undefined") ? phone : null
        property string tab: "recents"          // recents | contacts | keypad
        property string dialBuffer: ""
        readonly property real rowH: Math.round(root.unit * 0.13)
        readonly property real hdrH: Math.round(root.unit * 0.12)

        function fmtDur(s) {
            var m = Math.floor(s / 60), sec = s % 60
            return m + ":" + (sec < 10 ? "0" : "") + sec
        }
        function placeCall(number) { if (ph && number) ph.dial(number) }
        onVisibleChanged: if (visible && ph) ph.refresh()

        // reusable round action button (icon + colour)
        Component {
            id: callButton
            Rectangle {
                property string icon: "phone"
                property color bg: root.accent2
                property color fg: "white"
                property real d: root.unit * 0.12
                signal tapped()
                width: d; height: d; radius: d / 2; color: bg
                Loader {
                    anchors.centerIn: parent; width: parent.d * 0.5; height: width
                    sourceComponent: iconPainter
                    onLoaded: { item.name = parent.icon; item.col = parent.fg }
                }
                MouseArea { anchors.fill: parent; onClicked: parent.tapped() }
            }
        }

        // reusable avatar circle with initials
        Component {
            id: avatar
            Rectangle {
                property string initials: "#"
                property color bg: root.accent
                property real d: phoneView.rowH * 0.66
                // implicit size so a Loader with no explicit size (the call
                // overlay) reserves the right space instead of collapsing to 0.
                implicitWidth: d; implicitHeight: d
                width: d; height: d; radius: d / 2; color: bg
                Text {
                    anchors.centerIn: parent; text: parent.initials; color: "white"
                    font.bold: true; font.pixelSize: parent.d * 0.42
                }
            }
        }

        // ---- header: tab switch ----
        Row {
            id: phoneTabs
            x: root.pad; y: root.pad
            width: parent.width - root.pad * 2; height: phoneView.hdrH - root.pad
            spacing: root.pad
            Repeater {
                model: [ { k: "recents", t: "Recent" },
                         { k: "contacts", t: "Contacts" },
                         { k: "keypad", t: "Keypad" } ]
                Rectangle {
                    width: (phoneTabs.width - root.pad * 2) / 3
                    height: parent.height
                    radius: root.rad
                    color: phoneView.tab === modelData.k ? root.accent : root.surface2
                    Text {
                        anchors.centerIn: parent; text: modelData.t
                        color: phoneView.tab === modelData.k ? "white" : root.fg
                        font.pixelSize: root.unit * 0.036
                        font.bold: phoneView.tab === modelData.k
                    }
                    MouseArea { anchors.fill: parent; onClicked: phoneView.tab = modelData.k }
                }
            }
        }

        // ---- contacts search field (contacts tab) ----
        Rectangle {
            id: contactSearch
            visible: phoneView.tab === "contacts"
            x: root.pad; y: phoneView.hdrH
            width: parent.width - root.pad * 2; height: root.unit * 0.1
            radius: root.rad; color: root.surface2
            TextInput {
                id: contactQuery
                anchors.fill: parent
                anchors.leftMargin: root.pad * 1.5; anchors.rightMargin: root.pad * 1.5
                verticalAlignment: TextInput.AlignVCenter
                color: root.fg; font.pixelSize: root.unit * 0.04
                clip: true
                onTextChanged: if (phoneView.ph) phoneView.ph.setQuery(text)
                Text {
                    anchors.fill: parent; verticalAlignment: Text.AlignVCenter
                    visible: !contactQuery.text.length
                    text: "Search contacts"; color: root.dim; font.pixelSize: root.unit * 0.04
                }
            }
        }

        // ---- list area (recents / contacts) ----
        ListView {
            id: phoneList
            visible: phoneView.tab !== "keypad"
            x: root.pad
            y: phoneView.tab === "contacts" ? phoneView.hdrH + root.unit * 0.1 + root.pad : phoneView.hdrH
            width: parent.width - root.pad * 2
            height: parent.height - y - root.pad
            clip: true
            spacing: 0
            model: !phoneView.ph ? [] : (phoneView.tab === "recents" ? phoneView.ph.recents : phoneView.ph.contacts)

            delegate: Item {
                width: phoneList.width; height: phoneView.rowH
                property bool isRecent: phoneView.tab === "recents"
                property bool missed: isRecent && modelData.missed
                Loader {
                    id: av; anchors.verticalCenter: parent.verticalCenter
                    x: root.pad * 0.5
                    sourceComponent: avatar
                    onLoaded: {
                        item.initials = modelData.initials
                        item.bg = missed ? "#ff4d4f"
                                  : (isRecent && modelData.known === false ? root.surface2 : root.accent)
                    }
                }
                Column {
                    anchors.left: av.right; anchors.leftMargin: root.pad * 1.2
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - av.width - timeLbl.width - root.pad * 4
                    spacing: root.pad * 0.2
                    Text {
                        width: parent.width; elide: Text.ElideRight
                        text: modelData.name
                        color: missed ? "#ff6b6e" : root.fg
                        font.pixelSize: root.unit * 0.044; font.bold: true
                    }
                    Text {
                        width: parent.width; elide: Text.ElideRight
                        color: root.dim; font.pixelSize: root.unit * 0.032
                        text: isRecent
                              ? (modelData.missed ? "Missed call"
                                 : (modelData.incoming ? "Incoming" : "Outgoing")) + " · " + modelData.number
                              : (modelData.label ? modelData.label + " · " : "") + modelData.number
                    }
                }
                Text {
                    id: timeLbl
                    anchors.right: parent.right; anchors.rightMargin: root.pad
                    anchors.verticalCenter: parent.verticalCenter
                    visible: isRecent
                    text: isRecent ? modelData.whenText : ""
                    color: root.dim; font.pixelSize: root.unit * 0.032
                }
                Rectangle {
                    anchors.bottom: parent.bottom; width: parent.width; height: 1
                    color: root.surface2
                }
                MouseArea { anchors.fill: parent; onClicked: phoneView.placeCall(modelData.number) }
            }

            // empty state
            Text {
                anchors.centerIn: parent
                visible: phoneList.count === 0
                text: phoneView.tab === "recents" ? "No recent calls" : "No contacts"
                color: root.dim; font.pixelSize: root.unit * 0.04
            }
        }

        // ---- keypad ----
        Item {
            visible: phoneView.tab === "keypad"
            x: root.pad; y: phoneView.hdrH
            width: parent.width - root.pad * 2; height: parent.height - y - root.pad

            // buffer + backspace
            Item {
                id: bufRow
                width: parent.width; height: root.unit * 0.12
                Text {
                    anchors.left: parent.left; anchors.right: bsp.left
                    anchors.verticalCenter: parent.verticalCenter
                    text: phoneView.dialBuffer; color: root.fg
                    font.pixelSize: root.unit * 0.07; elide: Text.ElideLeft
                    horizontalAlignment: Text.AlignHCenter
                }
                Loader {
                    id: bsp; anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    width: root.unit * 0.08; height: width
                    sourceComponent: iconPainter
                    visible: phoneView.dialBuffer.length > 0
                    onLoaded: { item.name = "backspace"; item.col = root.dim }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: phoneView.dialBuffer = phoneView.dialBuffer.slice(0, -1)
                        onPressAndHold: phoneView.dialBuffer = ""
                    }
                }
            }

            Grid {
                id: pad
                anchors.top: bufRow.bottom; anchors.topMargin: root.pad
                anchors.horizontalCenter: parent.horizontalCenter
                columns: 3; rowSpacing: root.pad; columnSpacing: root.pad * 2
                property real key: Math.min((width > 0 ? parent.width : root.unit) * 0.22, root.unit * 0.14)
                Repeater {
                    model: ["1","2","3","4","5","6","7","8","9","*","0","#"]
                    Rectangle {
                        width: pad.key; height: pad.key; radius: width / 2
                        color: keyMa.pressed ? root.accent : root.surface2
                        Text {
                            anchors.centerIn: parent; text: modelData
                            color: keyMa.pressed ? "white" : root.fg
                            font.pixelSize: pad.key * 0.42; font.bold: true
                        }
                        MouseArea {
                            id: keyMa; anchors.fill: parent
                            onClicked: {
                                phoneView.dialBuffer += modelData
                                if (phoneView.ph && phoneView.ph.hasCall) phoneView.ph.sendDtmf(modelData)
                            }
                        }
                    }
                }
            }

            Loader {
                anchors.top: pad.bottom; anchors.topMargin: root.pad * 1.5
                anchors.horizontalCenter: parent.horizontalCenter
                sourceComponent: callButton
                onLoaded: {
                    item.icon = "phone"; item.bg = root.accent2
                    item.d = Qt.binding(function() { return root.unit * 0.14 })
                    item.tapped.connect(function() { phoneView.placeCall(phoneView.dialBuffer) })
                }
            }
        }

        // ---- active-call overlay ----
        Rectangle {
            id: callOverlay
            anchors.fill: parent
            radius: root.rad
            visible: phoneView.ph && phoneView.ph.hasCall
            color: root.surface
            // swallow taps so the list underneath isn't hit
            MouseArea { anchors.fill: parent }

            Column {
                anchors.centerIn: parent
                width: parent.width * 0.8
                spacing: root.pad * 1.2
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: root.unit * 0.22; height: width; radius: width / 2
                    color: root.accent
                    Text {
                        anchors.centerIn: parent; color: "white"
                        font.bold: true; font.pixelSize: parent.width * 0.42
                        text: {
                            var n = phoneView.ph ? (phoneView.ph.callName || phoneView.ph.callNumber) : ""
                            return n ? n.charAt(0).toUpperCase() : "#"
                        }
                    }
                }
                Text {
                    width: parent.width; horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    text: phoneView.ph ? (phoneView.ph.callName || phoneView.ph.callNumber) : ""
                    color: root.fg; font.bold: true; font.pixelSize: root.unit * 0.06
                }
                Text {
                    width: parent.width; horizontalAlignment: Text.AlignHCenter
                    visible: phoneView.ph && phoneView.ph.callName.length > 0
                    text: phoneView.ph ? phoneView.ph.callNumber : ""
                    color: root.dim; font.pixelSize: root.unit * 0.036
                }
                Text {
                    width: parent.width; horizontalAlignment: Text.AlignHCenter
                    text: !phoneView.ph ? "" : (phoneView.ph.connected
                          ? phoneView.fmtDur(phoneView.ph.callDuration)
                          : phoneView.ph.callStatus)
                    color: root.accent2; font.pixelSize: root.unit * 0.044
                }

                // action buttons
                Row {
                    anchors.horizontalCenter: parent.horizontalCenter
                    spacing: root.unit * 0.08
                    topPadding: root.pad
                    // incoming: answer + decline; otherwise mute + hangup
                    Loader {
                        sourceComponent: callButton
                        onLoaded: {
                            var incoming = phoneView.ph && phoneView.ph.incoming
                            item.icon = Qt.binding(function() {
                                return (phoneView.ph && phoneView.ph.incoming) ? "phone"
                                       : (phoneView.ph && phoneView.ph.muted ? "unmute" : "mute")
                            })
                            item.bg = Qt.binding(function() {
                                return (phoneView.ph && phoneView.ph.incoming) ? root.accent2
                                       : (phoneView.ph && phoneView.ph.muted ? root.accent : root.surface2)
                            })
                            item.fg = Qt.binding(function() {
                                return (phoneView.ph && phoneView.ph.incoming) ? "white" : root.fg
                            })
                            item.tapped.connect(function() {
                                if (!phoneView.ph) return
                                if (phoneView.ph.incoming) phoneView.ph.answer()
                                else phoneView.ph.toggleMute()
                            })
                        }
                    }
                    Loader {
                        sourceComponent: callButton
                        onLoaded: {
                            item.icon = "hangup"; item.bg = "#ff4d4f"; item.fg = "white"
                            item.tapped.connect(function() { if (phoneView.ph) phoneView.ph.hangup() })
                        }
                    }
                }
            }
        }
    }

    // -------------------------------------------------------- destination search
    // Full-area overlay: query line, geocode results, and an on-screen keyboard
    // (usable while moving, so a passenger can enter a destination).
    Rectangle {
        id: searchOverlay
        visible: root.searching
        x: root.sx; y: root.sy; width: root.sw; height: root.sh
        radius: root.rad; color: root.surface; clip: true; z: 50

        readonly property real kbH: height * 0.5
        readonly property real queryH: Math.round(root.unit * 0.11)
        // The keyboard stays tucked away while the saved-places list is showing
        // (so the whole list fits); tapping the query line brings it up.
        property bool kbForced: false
        readonly property bool kbShown: !root.chargerMode
                                        && (kbForced || root.searchText.length > 0 || root.pickPlace !== ""
                                            || !root.havePlaces)
        onVisibleChanged: if (!visible) kbForced = false

        // debounce live geocoding as the user types
        Timer {
            id: searchDebounce; interval: 450
            onTriggered: if (root.navMap) root.navMap.search(root.searchText)
        }

        function typeChar(c) { root.searchText += c; searchDebounce.restart() }
        function backspace() { root.searchText = root.searchText.slice(0, -1); searchDebounce.restart() }
        function runSearch() { searchDebounce.stop(); if (root.navMap) root.navMap.search(root.searchText) }

        // --- query line + cancel ---
        Item {
            id: queryRow
            x: root.pad; y: root.pad
            width: parent.width - root.pad * 2; height: searchOverlay.queryH
            Text {
                anchors.left: parent.left; anchors.right: cancelBtn.left; anchors.rightMargin: root.pad
                anchors.verticalCenter: parent.verticalCenter
                elide: Text.ElideLeft
                color: (root.searchText.length || root.chargerMode) ? root.fg : root.dim
                font.pixelSize: parent.height * 0.5
                text: root.chargerMode ? "Charging stations nearby"
                      : root.searchText.length ? root.searchText
                      : root.pickPlace === "home" ? "Search for your home address"
                      : root.pickPlace === "work" ? "Search for your work address"
                      : searchOverlay.kbShown ? "Type a destination" : "Tap to type a destination"
            }
            MouseArea {
                anchors.left: parent.left; anchors.right: cancelBtn.left
                anchors.top: parent.top; anchors.bottom: parent.bottom
                onClicked: if (!root.chargerMode) searchOverlay.kbForced = true
            }
            Rectangle {
                id: cancelBtn
                anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                width: parent.height * 1.7; height: parent.height * 0.82; radius: height / 2
                color: root.surface2
                Text { anchors.centerIn: parent; color: root.fg; font.pixelSize: parent.height * 0.4; text: "Cancel" }
                MouseArea {
                    anchors.fill: parent
                    onClicked: {
                        root.searchText = ""
                        if (root.pickPlace) root.pickPlace = ""   // back to the places list
                        else if (root.chargerMode) root.chargerMode = false
                        else root.searching = false
                    }
                }
            }
        }

        // --- saved places (shown until the user types): Home, Work, recents ---
        ListView {
            id: placesList
            visible: root.havePlaces && root.searchText.length < 2 && !root.pickPlace && !root.chargerMode
            anchors.left: parent.left; anchors.right: parent.right
            anchors.top: queryRow.bottom; anchors.topMargin: root.pad
            anchors.bottom: searchOverlay.kbShown ? keyboard.top : parent.bottom; anchors.bottomMargin: root.pad
            anchors.leftMargin: root.pad; anchors.rightMargin: root.pad
            clip: true
            model: {
                if (!root.havePlaces) return []
                var pl = carScreen.places, out = []
                out.push({ kind: "home", icon: "home", title: "Home", place: pl.home || null })
                out.push({ kind: "work", icon: "work", title: "Work", place: pl.work || null })
                if (carScreen.evElectric)
                    out.push({ kind: "chargers", icon: "bolt", title: "Charging stations nearby", place: null })
                var rec = carScreen.recentPlaces || []
                for (var i = 0; i < rec.length; i++)
                    out.push({ kind: "recent", icon: "recent", index: i, place: rec[i],
                               title: root.splitLabel(rec[i].label).title })
                return out
            }
            delegate: Rectangle {
                width: placesList.width; height: root.unit * 0.1
                color: plArea.pressed ? root.surface2 : "transparent"
                readonly property bool saved: modelData.place !== null
                Loader {
                    id: plIcon
                    anchors.left: parent.left; anchors.leftMargin: root.pad
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.height * 0.5; height: width
                    sourceComponent: iconPainter
                    onLoaded: {
                        item.name = modelData.icon
                        item.col = modelData.kind === "recent" ? root.dim
                                 : modelData.kind === "chargers" ? root.accent2 : root.accent
                    }
                }
                Column {
                    anchors.left: plIcon.right; anchors.leftMargin: root.pad
                    anchors.right: parent.right; anchors.rightMargin: root.pad
                    anchors.verticalCenter: parent.verticalCenter
                    Text {
                        width: parent.width; elide: Text.ElideRight
                        color: root.fg; font.pixelSize: root.unit * 0.034; font.bold: modelData.kind !== "recent"
                        text: modelData.title
                    }
                    Text {
                        width: parent.width; elide: Text.ElideRight
                        color: root.dim; font.pixelSize: root.unit * 0.026
                        visible: text.length > 0
                        text: modelData.kind === "recent"
                              ? root.splitLabel(modelData.place.label).sub
                              : modelData.kind === "chargers" ? "From OpenStreetMap, within 25 km"
                              : (saved ? modelData.place.label : "Tap to set")
                    }
                }
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: root.surface2 }
                MouseArea {
                    id: plArea
                    anchors.fill: parent
                    onClicked: {
                        if (modelData.kind === "chargers") root.openChargers()
                        else if (saved) root.goToPlace(modelData.place, modelData.kind === "recent")
                        else root.pickPlace = modelData.kind     // Home/Work not set yet: pick it
                    }
                    // Hold: change Home/Work, or forget a recent destination.
                    onPressAndHold: {
                        if (modelData.kind === "chargers") return
                        if (modelData.kind === "recent") carScreen.removeRecentPlace(modelData.index)
                        else root.pickPlace = modelData.kind
                    }
                }
            }
        }

        // --- results ---
        ListView {
            id: results
            anchors.left: parent.left; anchors.right: parent.right
            anchors.top: queryRow.bottom; anchors.topMargin: root.pad
            anchors.bottom: searchOverlay.kbShown ? keyboard.top : parent.bottom; anchors.bottomMargin: root.pad
            anchors.leftMargin: root.pad; anchors.rightMargin: root.pad
            clip: true
            visible: !placesList.visible
            model: {
                if (!root.navMap) return null
                if (root.chargerMode) return root.navMap.chargerModel
                var saved = root.savedMatches(root.searchText)
                // Drop online hits that are one of the saved places shown above.
                var online = root.navMap.geocodeModel.filter(function(r) {
                    for (var i = 0; i < saved.length; i++)
                        if (saved[i].address.text === r.address.text
                                || saved[i].coordinate.distanceTo(r.coordinate) < 60) return false
                    return true
                })
                return saved.concat(online)
            }
            delegate: Rectangle {
                width: results.width; height: root.unit * 0.1
                color: resArea.pressed ? root.surface2 : "transparent"
                // Saved places (Home/Work/recent) carry an icon like the places list.
                Loader {
                    id: resIcon
                    active: !!modelData._kind
                    anchors.left: parent.left; anchors.leftMargin: active ? root.pad : 0
                    anchors.verticalCenter: parent.verticalCenter
                    width: active ? parent.height * 0.42 : 0; height: width
                    sourceComponent: iconPainter
                    onLoaded: {
                        item.name = modelData._kind
                        item.col = modelData._kind === "recent" ? root.dim : root.accent
                    }
                }
                Column {
                    anchors.left: resIcon.right; anchors.right: distText.left
                    anchors.leftMargin: root.pad; anchors.rightMargin: root.pad
                    anchors.verticalCenter: parent.verticalCenter
                    Text {
                        width: parent.width
                        elide: Text.ElideRight; color: root.fg; font.pixelSize: root.unit * 0.033
                        font.bold: !!modelData.sub
                        text: modelData.title || modelData.address.text
                    }
                    // "street, town" for places; power/points/operator for chargers.
                    Text {
                        width: parent.width; visible: text.length > 0
                        elide: Text.ElideRight; color: root.dim; font.pixelSize: root.unit * 0.026
                        text: modelData.sub || ""
                    }
                }
                // Distance from here (results are sorted nearest-first).
                Text {
                    id: distText
                    anchors.right: parent.right; anchors.rightMargin: root.pad
                    anchors.verticalCenter: parent.verticalCenter
                    color: root.dim; font.pixelSize: root.unit * 0.028
                    text: (root.navMap && modelData._dist !== undefined)
                          ? root.navMap._fmtDist(modelData._dist) : ""
                }
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: root.surface2 }
                MouseArea {
                    id: resArea
                    anchors.fill: parent
                    onClicked: {
                        var c = modelData.coordinate, label = modelData.address.text
                        if (root.pickPlace && root.havePlaces) {
                            // Choosing Home/Work: save it and go back to the places list.
                            carScreen.setPlace(root.pickPlace, label, c.latitude, c.longitude)
                            root.pickPlace = ""; root.searchText = ""
                            return
                        }
                        if (modelData._kind) {   // a saved place listed above the online hits
                            root.goToPlace(modelData._place, modelData._kind === "recent")
                            return
                        }
                        // A charger picked during a trip becomes a stop: the
                        // original destination is offered again after it.
                        if (root.navMap) {
                            if (root.chargerMode && root.navigating) root.navMap.navigateVia(c, label)
                            else root.navMap.navigateTo(c, label)
                        }
                        if (root.havePlaces && !root.chargerMode) carScreen.addRecentPlace(label, c.latitude, c.longitude)
                        root.searching = false; root.searchText = ""
                    }
                }
            }
            Text {
                anchors.centerIn: parent
                visible: results.count === 0 && (root.chargerMode || root.searchText.length >= 2)
                color: root.dim; font.pixelSize: root.unit * 0.032
                text: root.chargerMode
                      ? ((root.navMap && root.navMap.chargerSearching) ? "Looking for chargers…"
                                                                       : "No chargers found within 25 km")
                      : (root.navMap && root.navMap.searching) ? "Searching…" : "No results"
            }
        }

        // --- on-screen QWERTY keyboard ---
        Column {
            id: keyboard
            visible: searchOverlay.kbShown
            anchors.bottom: parent.bottom; anchors.bottomMargin: root.pad
            anchors.horizontalCenter: parent.horizontalCenter
            width: parent.width - root.pad * 2
            height: searchOverlay.kbH
            spacing: root.pad * 0.5
            // 4 character rows (a top number row for house numbers) + the action row.
            property real rowH: (height - spacing * 4) / 5

            Repeater {
                model: [ "1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm" ]
                Row {
                    anchors.horizontalCenter: parent.horizontalCenter
                    spacing: root.pad * 0.5
                    property string letters: modelData
                    Repeater {
                        model: parent.letters.length
                        Rectangle {
                            width: (keyboard.width - root.pad * 0.5 * 9) / 10
                            height: keyboard.rowH; radius: root.rad * 0.5
                            color: keyArea.pressed ? root.accent : root.surface2
                            property string ch: parent.letters.charAt(index)
                            Text {
                                anchors.centerIn: parent
                                color: keyArea.pressed ? "white" : root.fg
                                font.pixelSize: parent.height * 0.42; text: parent.ch
                            }
                            MouseArea { id: keyArea; anchors.fill: parent; onClicked: searchOverlay.typeChar(parent.ch) }
                        }
                    }
                }
            }
            // bottom row: space, backspace, search
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: root.pad * 0.5
                Rectangle {
                    width: keyboard.width * 0.5; height: keyboard.rowH; radius: root.rad * 0.5
                    color: spaceArea.pressed ? root.accent : root.surface2
                    Text { anchors.centerIn: parent; color: root.fg; font.pixelSize: parent.height * 0.34; text: "space" }
                    MouseArea { id: spaceArea; anchors.fill: parent; onClicked: searchOverlay.typeChar(" ") }
                }
                Rectangle {
                    width: keyboard.width * 0.22; height: keyboard.rowH; radius: root.rad * 0.5
                    color: bsArea.pressed ? root.accent : root.surface2
                    Text { anchors.centerIn: parent; color: root.fg; font.pixelSize: parent.height * 0.4; text: "⌫" }
                    MouseArea { id: bsArea; anchors.fill: parent; onClicked: searchOverlay.backspace() }
                }
                Rectangle {
                    width: keyboard.width * 0.27; height: keyboard.rowH; radius: root.rad * 0.5
                    color: root.accent
                    Text { anchors.centerIn: parent; color: "white"; font.pixelSize: parent.height * 0.36; font.bold: true; text: "Search" }
                    MouseArea { anchors.fill: parent; onClicked: searchOverlay.runSearch() }
                }
            }
        }
    }

    // Full-area play-queue overlay: the current player's track list (from MPRIS
    // TrackList). Tap a row to jump to that song. Opened by tapping the artwork.
    Rectangle {
        id: queueOverlay
        visible: root.showQueue
        x: root.sx; y: root.sy; width: root.sw; height: root.sh
        radius: root.rad; color: root.surface; clip: true; z: 51

        Item {
            id: qHeader
            x: root.pad; y: root.pad
            width: parent.width - root.pad * 2; height: Math.round(root.unit * 0.11)
            Text {
                anchors.left: parent.left; anchors.right: closeQ.left; anchors.rightMargin: root.pad
                anchors.verticalCenter: parent.verticalCenter
                elide: Text.ElideRight; color: root.fg
                font.pixelSize: parent.height * 0.48; font.bold: true
                text: qsTr("Up next") + (root.hasMedia && root.mediaSrc.title ? "  ·  " + root.mediaSrc.title : "")
            }
            Rectangle {
                id: closeQ
                anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                width: parent.height * 1.7; height: parent.height * 0.82; radius: height / 2
                color: root.surface2
                Text { anchors.centerIn: parent; color: root.fg; font.pixelSize: parent.height * 0.4; text: qsTr("Close") }
                MouseArea { anchors.fill: parent; onClicked: root.showQueue = false }
            }
        }

        ListView {
            id: queueList
            anchors.left: parent.left; anchors.right: parent.right
            anchors.top: qHeader.bottom; anchors.topMargin: root.pad
            anchors.bottom: parent.bottom; anchors.bottomMargin: root.pad
            anchors.leftMargin: root.pad; anchors.rightMargin: root.pad
            clip: true
            model: root.hasMedia ? root.mediaSrc.queue : []
            delegate: Rectangle {
                width: queueList.width; height: root.unit * 0.105
                color: qRow.pressed ? root.surface2 : "transparent"
                Row {
                    anchors.left: parent.left; anchors.right: parent.right
                    anchors.leftMargin: root.pad; anchors.rightMargin: root.pad
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: root.pad
                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: root.unit * 0.022; height: width; radius: width / 2
                        color: modelData.current ? root.accent : "transparent"
                    }
                    Column {
                        width: parent.width - root.unit * 0.022 - parent.spacing
                        Text {
                            width: parent.width; elide: Text.ElideRight
                            color: modelData.current ? root.accent : root.fg
                            font.pixelSize: root.unit * 0.034; font.bold: modelData.current === true
                            text: modelData.title ? modelData.title : qsTr("Unknown track")
                        }
                        Text {
                            width: parent.width; elide: Text.ElideRight
                            color: root.dim; font.pixelSize: root.unit * 0.026
                            text: modelData.artist ? modelData.artist : ""
                        }
                    }
                }
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: root.surface2 }
                MouseArea {
                    id: qRow
                    anchors.fill: parent
                    onClicked: { root.mediaSrc.goToTrack(modelData.id); root.showQueue = false }
                }
            }
            Text {
                anchors.centerIn: parent
                visible: queueList.count === 0
                color: root.dim; font.pixelSize: root.unit * 0.032
                horizontalAlignment: Text.AlignHCenter
                width: parent.width - root.pad * 2; wrapMode: Text.Wrap
                text: qsTr("No track list available from this player")
            }
        }
    }

}
