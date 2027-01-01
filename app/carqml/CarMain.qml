import QtQuick 2.6
import QtPositioning 5.0
import Sailfish.Silica 1.0

// The UI projected to the head unit, built from Sailfish Silica components.
// It renders offscreen at the car's resolution (CarScreen sizes this root to
// the negotiated content rect) and receives the car's touch events.
//
// Layout: the map fills the screen; over it sit a docked navigation rail (at
// the driver's edge, or along the bottom on a tall screen, unless the car
// Settings put it on another edge), glass cards for the turn and the trip,
// round map buttons, and a docked "now playing" panel. The other rail entries
// (phone, apps, settings, games) open panes that fill the area beside the
// rail.
//
// Silica's sizes (Theme.itemSizeSmall, Theme.fontSizeMedium, the icons) are the
// phone's, not the car's. So everything but the map lives in one container
// (`ui`) laid out in the phone's Theme units and scaled as a whole to the
// car's screen: see carScale. Colours come from the phone's ambience through
// the container's palette; the car's day / night mode picks the colour scheme.
//
// The parts are separate files; each gets this root as `car` and reads sizes,
// colours and state through it.
Rectangle {
    id: root

    // Preview-only: Controller sets this true to run a no-input nav self-test.
    property bool previewTest: false
    onPreviewTestChanged: if (previewTest && navMap && navMap._selfTest) navMap._selfTest()

    // Route a diagnostic line to the device's durable log (~/carfish.log)
    // via the C++ carScreen bridge.
    function mlog(s) {
        if (typeof carScreen !== "undefined" && carScreen)
            carScreen.log("map: " + s)
        else
            console.log("map: " + s)
    }

    // --- backends (context properties set by CarScreen) ---
    // A test scene can hand in stand-ins instead (sample player, contacts...).
    property var mediaSrc: (typeof media !== "undefined") ? media : null
    property var phoneSrc: (typeof phone !== "undefined") ? phone : null
    property var appsSrc: (typeof appList !== "undefined") ? appList : null
    property var ledsSrc: (typeof leds !== "undefined") ? leds : null
    property var statusSrc: (typeof phoneStatus !== "undefined") ? phoneStatus : null
    property var gamesSrc: (typeof games !== "undefined") ? games : null
    readonly property bool hasCar: typeof carScreen !== "undefined" && !!carScreen
    readonly property bool hasMedia: !!root.mediaSrc && root.mediaSrc.hasPlayer
    // Whether the music player is playing (false with no player open).
    readonly property bool playing: root.hasMedia && root.mediaSrc.playing

    // --- scale ---
    // NB: bindings here reference their siblings via the explicit `root.`
    // prefix. A bare reference to another of root's own custom properties has
    // failed dependency tracking (the value was computed once and never
    // updated, leaving every pane zero-sized). Keep the prefix.
    readonly property real unit: Math.min(width, height)
    // The density (dpi) the head unit reported for its screen; 0 = unknown.
    readonly property int density: root.hasCar && carScreen.density !== undefined ? carScreen.density : 0
    // Car pixels per Theme pixel.
    //
    // With a density: 0.75 car dp (1/160 inch at that density) per Theme pixel
    // at pixel ratio 1, so text and touch targets have the same physical size
    // in every car, a little larger than on the phone for a screen at arm's
    // length. A head unit picks its density for exactly this: the same panel
    // offered as 1920x1080 at 185 dpi and as 1280x720 at 123 gets the same
    // layout. (0.75 makes the standard pairs, 480 pixels at 160 dpi and 720
    // at 240, come out with a short edge of 640 Theme pixels.)
    //
    // Without one (MirrorLink, a preview): the short edge shows as much as a
    // 640 pixel edge does at pixel ratio 1, growing at half the rate past 720
    // car pixels.
    //
    // Either way the short edge stays between 560 and 1300 Theme pixels: the
    // layout needs the first, and no density claim gets to shrink the UI
    // beyond the second.
    //
    // On top of that comes the user's own size (car Settings), which may go
    // past the second bound but not the first.
    readonly property real sizeFactor: root.hasCar && carScreen.uiScale !== undefined ? carScreen.uiScale / 100 : 1
    readonly property real carScale: {
        var s = root.density > 0 ? root.density / 160 * 0.75
                                 : (root.unit <= 720 ? root.unit : 720 + (root.unit - 720) * 0.5) / 640
        s = Math.max(root.unit / 1300, Math.min(root.unit / 560, s))
        s = Math.min(root.unit / 560, s * root.sizeFactor)
        return Math.max(0.2, s / Theme.pixelRatio)
    }
    // The screen in Theme units: what `ui` and everything in it is laid out in.
    readonly property real uiW: width / root.carScale
    readonly property real uiH: height / root.carScale
    readonly property bool landscape: width >= height

    // Right-hand drive (car Settings screen): the layout mirrors so the map
    // controls (and the rail, where it docks by itself) sit on the driver's
    // side.
    readonly property bool rhd: root.hasCar && carScreen.rightHandDrive === true

    // --- layout (Theme units) ---
    // The edge the rail docks at. By itself: the driver's side, or the bottom
    // on a screen taller than wide. The car Settings can name an edge, apart
    // from the driving side: a car may keep its own controls along one edge.
    readonly property string railPref: root.hasCar && carScreen.railSide !== undefined ? carScreen.railSide : "auto"
    readonly property string railSide: root.railPref === "left" || root.railPref === "right"
                                       || root.railPref === "top" || root.railPref === "bottom"
                                       ? root.railPref
                                       : (root.landscape ? (root.rhd ? "right" : "left") : "bottom")
    readonly property bool railVertical: root.railSide === "left" || root.railSide === "right"
    readonly property real railT: Theme.itemSizeMedium
    readonly property real railX: root.railSide === "right" ? root.uiW - root.railT : 0
    readonly property real railY: root.railSide === "bottom" ? root.uiH - root.railT : 0
    readonly property real railW: root.railVertical ? root.railT : root.uiW
    readonly property real railH: root.railVertical ? root.uiH : root.railT
    // content box (beside the rail): the panes fill it.
    readonly property real cx: root.railSide === "left" ? root.railT : 0
    readonly property real cw: root.railVertical ? root.uiW - root.railT : root.uiW
    readonly property real boxTop: root.railSide === "top" ? root.railT : 0
    readonly property real boxH: root.railVertical ? root.uiH : root.uiH - root.railT
    readonly property real ch: root.boxH - root.callOff
    readonly property real cy: root.boxTop + root.callOff
    // The box is clearly wider than tall: now playing is a column at its far
    // side, otherwise a strip along its bottom. (Its shape, not the screen's:
    // a rail along the top of a wide screen leaves a wide box, one at the side
    // of an upright screen a narrow one.)
    readonly property bool wideBox: root.cw > root.boxH * 1.1
    // A call does not take the screen from the map: the call bar (CallBar.qml)
    // docks along the top of the content box, which gets that much lower. On
    // the Phone pane, which shows the call itself, there is no bar.
    readonly property bool inCall: !!root.phoneSrc && root.phoneSrc.hasCall === true
    readonly property bool callBarShown: root.inCall && root.activeApp !== "phone"
    readonly property real callBarH: Theme.itemSizeMedium
    property real callOff: root.callBarShown ? root.callBarH : 0
    Behavior on callOff { NumberAnimation { duration: 200; easing.type: Easing.InOutQuad } }

    // which rail item is active: "maps"/"media" show the dashboard, "apps" the
    // app launcher, "phone" the phone screen, "settings" the car settings.
    readonly property bool onDash: activeApp === "maps" || activeApp === "media"

    // The now-playing panel: a column docked at the far side (wide box) or a
    // strip along the bottom (a narrow one); a slimmer bar under a full-screen
    // map.
    readonly property real medColW: Math.round(Math.max(Theme.itemSizeHuge * 2,
                                                        Math.min(root.cw * 0.3, Theme.itemSizeHuge * 2.8)))
    // A strip too narrow for the title beside the buttons (an upright screen)
    // is higher: there the buttons go under the title (NowPlaying.stacked).
    readonly property bool stripStacked: !root.wideBox && root.cw < Theme.itemSizeHuge * 4.5
    readonly property real stripH: Theme.itemSizeExtraLarge + Theme.paddingLarge
                                   + (root.stripStacked ? Theme.itemSizeSmall - Theme.paddingLarge : 0)
    readonly property real minibarH: Theme.itemSizeLarge
    readonly property bool medColumn: root.wideBox && !root.mapExpanded
    readonly property real medW: root.medColumn ? root.medColW : root.cw
    // Some want the map alone (car Settings): no bar under it at all.
    readonly property bool hidePlayer: root.hasCar && carScreen.hidePlayer === true
    // (A call's bar takes the place of the bar under a full-screen map in a
    // wide box: there is no height for both and the driving cards.)
    readonly property real medH: root.medColumn ? root.ch
                                 : !root.mapExpanded ? root.stripH
                                 : (root.hidePlayer || (root.callBarShown && root.wideBox) ? 0 : root.minibarH)
    readonly property real medX: root.medColumn && !root.rhd ? root.cx + root.cw - root.medW : root.cx
    readonly property real medY: root.cy + root.ch - root.medH

    // The part of the map no panel covers. Map overlays (turn card, buttons,
    // trip card) are laid out inside it and the car is kept at its centre.
    readonly property real freeX: root.medColumn && root.rhd ? root.cx + root.medW : root.cx
    readonly property real freeW: root.medColumn ? root.cw - root.medW : root.cw
    readonly property real freeY: root.cy
    readonly property real freeH: root.medColumn ? root.ch : root.ch - root.medH

    // --- theme ---
    // Night mode comes from the head unit's sensor or the car Settings screen
    // (via CarScreen) and picks the Silica colour scheme; the colours are the
    // phone's ambience.
    // themeOverride: preview stills only (0 day, 1 night); -1 follows the car.
    property int themeOverride: -1
    readonly property bool night: root.themeOverride >= 0 ? root.themeOverride === 1
                                                           : (root.hasCar ? carScreen.nightMode : true)
    readonly property var pal: ui.palette
    // Panels over the map: the scheme's overlay colour, see-through.
    readonly property color glass: Theme.rgba(ui.palette.overlayBackgroundColor, root.night ? 0.82 : 0.88)
    readonly property color glassDocked: Theme.rgba(ui.palette.overlayBackgroundColor, 0.93)
    readonly property color hl: ui.palette.highlightColor
    readonly property color wash: Theme.rgba(ui.palette.highlightBackgroundColor, Theme.highlightBackgroundOpacity)
    readonly property color hairline: Theme.rgba(ui.palette.primaryColor, 0.12)
    // Glass cards get this edge: by day they sit light on a light map.
    readonly property color glassEdge: Theme.rgba(ui.palette.primaryColor, root.night ? 0.0 : 0.16)
    readonly property real edgeW: Math.max(1, Math.round(Theme.pixelRatio))
    // What stays the same in every ambience: a posted limit is a road sign,
    // a missed call and a low battery are red, answering a call is green.
    readonly property color danger: "#e5392f"
    readonly property color caution: "#f5a623"
    readonly property color go: "#2fb968"
    // The route line takes the ambience colour, unless live traffic may be
    // drawn along it and the colour would read as one of the traffic colours
    // (red to yellow): then it stays blue.
    readonly property color routeColor: {
        var c = ui.palette.highlightColor
        var h = root.hueOf(c)
        var trafficHue = h >= 0 && (h < 0.19 || h > 0.92)
        var traffic = root.hasCar && carScreen.trafficKey !== undefined && carScreen.trafficKey !== ""
        return traffic && trafficHue ? (root.night ? "#1fb4e0" : "#0f7fb0") : c
    }
    // A colour's hue, 0..1 (-1 for a grey). Qt 5.6's QML colours only give
    // r, g, b.
    function hueOf(c) {
        var mx = Math.max(c.r, c.g, c.b), mn = Math.min(c.r, c.g, c.b), d = mx - mn
        if (d < 0.08) return -1
        var h = mx === c.r ? ((c.g - c.b) / d) % 6 : (mx === c.g ? (c.b - c.r) / d + 2 : (c.r - c.g) / d + 4)
        h /= 6
        return h < 0 ? h + 1 : h
    }

    // --- interactive state ---
    property string activeApp: "maps"
    // Tap the map to expand it full-screen (media collapses to a bottom bar);
    // tap the bar to return to the split view.
    // With the player hidden (hidePlayer) there is no bar: the map starts out
    // expanded, the rail's music button brings the player up, and once it is
    // gone again the map is what is open.
    property bool mapExpanded: root.hidePlayer
    onMapExpandedChanged: if (root.mapExpanded && root.hidePlayer && root.activeApp === "media") root.activeApp = "maps"
    // A tap on the full map puts the map's buttons away (traffic, compass,
    // overview, zoom, the trip card's own) and the cards move to the edge in
    // their place; another tap brings them back. The choice is kept while the
    // app runs, but only the full map goes by it, and a route preview needs
    // its taps for the routes: there the buttons are always on show.
    property bool mapBare: false
    readonly property bool mapControls: !root.mapBare || !root.mapExpanded
                                        || (!!root.navMap && root.navMap.previewing)
    // destination search / navigation (driven by TileMap)
    property bool searching: false
    property string searchText: ""
    // Saved-place picking: "home"/"work" while the search is choosing that
    // place (the next result tapped is saved instead of navigated to).
    property string pickPlace: ""
    onSearchingChanged: if (!searching) { pickPlace = ""; nearby = "" }
    // The search pane is listing stations nearby instead of geocoding:
    // "charging" or "fuel" ("" = it is not).
    property string nearby: ""
    // What the trip's stop button looks for. A car that does not say what it
    // runs on most likely burns something, and a plug-in hybrid can go on
    // with fuel; the search pane lists chargers for both of them too.
    readonly property string stationKind: root.hasCar && carScreen.evElectric ? "charging" : "fuel"
    readonly property bool mayCharge: !root.hasCar || !carScreen.fuelOnly
    readonly property var stationText: ({
        charging: { title: "Charging stations nearby", busy: "Looking for chargers…",
                    none: "No chargers found within 25 km", stop: "Charging stop", after: "After charging" },
        fuel: { title: "Petrol stations nearby", busy: "Looking for petrol stations…",
                none: "No petrol stations found within 25 km", stop: "Petrol stop", after: "After refuelling" }
    })
    // Silica has no petrol pump among its icons.
    function stationIcon(kind) {
        return kind === "fuel" ? Qt.resolvedUrl("icon-m-fuel.png") : "image://theme/icon-m-charging"
    }
    property bool showQueue: false   // the play-queue / track-list pane
    readonly property var navMap: (realMap.status === Loader.Ready && realMap.item) ? realMap.item : null
    readonly property bool navigating: navMap ? navMap.navigating : false

    // A small wide box: beside now playing the map is too narrow for
    // the turn, the trip and the speed. So while a route is driven the map
    // has the screen (now playing as the bar under it): a route that starts
    // expands it, and when now playing is opened it goes back to the bar by
    // itself, a while after the last touch. MapChrome shows a shorter trip
    // card meanwhile.
    readonly property bool narrowSplit: root.wideBox && root.cw - root.medColW < Theme.itemSizeHuge * 3.7
    onNavigatingChanged: if (root.navigating && root.narrowSplit && root.onDash) root.mapExpanded = true
    Timer {
        id: backToMap
        interval: 20000
        running: root.navigating && root.narrowSplit && root.onDash && !root.mapExpanded
                 && !root.searching && !root.showQueue
        onTriggered: root.openApp("maps")
    }

    function openApp(key) {
        root.searching = false; root.showQueue = false
        root.activeApp = key
        if (key === "maps") root.mapExpanded = true        // focus the map
        else if (key === "media") root.mapExpanded = false // split, show now-playing
    }
    function openSearch() {
        root.searching = true; root.mapExpanded = true
    }
    function openStations(kind) {
        root.searchText = ""; root.pickPlace = ""
        root.nearby = kind; root.searching = true
        if (root.navMap) root.navMap.findStations(kind)
    }
    onPickPlaceChanged: if (root.navMap) root.navMap.geocodeModel = [] // no stale results
    readonly property bool havePlaces: root.hasCar && carScreen.places !== undefined
    // Shows the way to a place on the map, to be started from there (the
    // route preview): closes the search and brings the map forward.
    // remember: the place joins the recent destinations once the route is
    // started (not Home or Work, which have their own rows).
    property bool rememberPreview: false
    function previewPlace(coord, label, remember) {
        if (!root.navMap || !coord) return
        root.searching = false; root.searchText = ""; root.showQueue = false
        root.activeApp = "maps"; root.mapExpanded = true
        root.rememberPreview = remember === true
        root.navMap.previewTo(coord, label, true)
    }
    Connections {
        target: root.navMap
        onPreviewStarted: if (root.rememberPreview && root.havePlaces)
                              carScreen.addRecentPlace(label, latitude, longitude)
    }
    // A saved/recent place {label, lat, lon}.
    function goToPlace(pl, bumpRecent) {
        if (!pl) return
        root.previewPlace(QtPositioning.coordinate(pl.lat, pl.lon), pl.label, bumpRecent)
    }
    // A destination sent from the phone (its Destination page, or a geo:
    // link opened there): shown like one picked here, as soon as the map is up.
    // (A test scene holds this back until its own GPS position is in place.)
    property bool acceptSent: true
    onAcceptSentChanged: root.takeSentDestination()
    function takeSentDestination() {
        if (!root.acceptSent || !root.hasCar || !root.navMap || carScreen.sentDestination === undefined) return
        var d = carScreen.sentDestination
        if (!d || d.lat === undefined) return
        carScreen.takeSentDestination()
        root.mlog("destination from the phone")
        root.previewPlace(QtPositioning.coordinate(d.lat, d.lon), d.label, true)
    }
    onNavMapChanged: root.takeSentDestination()
    Connections {
        target: root.hasCar ? carScreen : null
        ignoreUnknownSignals: true
        onSentDestinationChanged: root.takeSentDestination()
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
        if (!root.havePlaces || root.pickPlace || root.nearby) return []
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

    color: "black"

    // ---------------------------------------------------------------- the map
    // The map fills the screen behind everything, in car pixels (not scaled
    // with the UI). Its overlays live in MapChrome, over the part no panel
    // covers, and the car is kept at that part's centre.
    // Live OSM map: the self-contained TileMap (tiles + GPS + Nominatim search
    // + OSRM / TomTom routing).
    Loader {
        id: realMap
        anchors.fill: parent
        // Hidden under a pane that covers it: nothing to draw or encode.
        visible: root.onDash && !root.searching && !root.showQueue
        source: Qt.resolvedUrl("TileMap.qml")
        onStatusChanged: root.mlog("map status=" + status + (status === Loader.Error ? " ERROR" : ""))
    }
    // Where the car sits in the free area. Navigating: two thirds across,
    // clear of the turn and trip cards at the driver's edge, and (heading-up)
    // lower down, so more of the road ahead shows. Fixed fractions, not the
    // cards' edges: those change with the text.
    readonly property real carFx: !root.navigating ? 0.5 : (root.rhd ? 0.32 : 0.68)
    // In 3D it sits near the bottom: the view is the road ahead.
    // On a narrow map the trip card fills the lower part: the car moves up.
    readonly property real carFy: mapChrome.tripStacked ? (root.navMap && root.navMap._tilted ? 0.45 : 0.36)
                                  : root.navMap && root.navMap._tilted ? 0.78
                                  : (root.navigating && root.navMap && root.navMap.headingUp ? 0.64 : 0.5)
    Binding { target: realMap.item; property: "focusX"; when: realMap.status === Loader.Ready
              value: Math.round((root.freeX + root.freeW * root.carFx) * root.carScale - root.width / 2) }
    Binding { target: realMap.item; property: "focusY"; when: realMap.status === Loader.Ready
              value: Math.round((root.freeY + root.freeH * root.carFy) * root.carScale - root.height / 2) }
    Binding { target: realMap.item; property: "night"; value: root.night; when: realMap.status === Loader.Ready }
    Binding { target: realMap.item; property: "routeColor"; value: root.routeColor; when: realMap.status === Loader.Ready }
    Binding { target: realMap.item; property: "markerColor"; value: root.hl; when: realMap.status === Loader.Ready }
    Binding { target: realMap.item; property: "fontFamily"; value: Theme.fontFamily; when: realMap.status === Loader.Ready }
    // Where a whole route is laid out: the part of the map no card covers.
    Binding { target: realMap.item; property: "viewArea"; when: realMap.status === Loader.Ready
              value: Qt.rect((mapChrome.x + mapChrome.fitRect.x) * root.carScale,
                             (mapChrome.y + mapChrome.fitRect.y) * root.carScale,
                             mapChrome.fitRect.width * root.carScale, mapChrome.fitRect.height * root.carScale) }
    // The map credit in the free area's bottom corner, under the speed badge.
    Binding { target: realMap.item; property: "creditRightMargin"; when: realMap.status === Loader.Ready
              value: Math.round(root.width - (root.freeX + root.freeW - Theme.paddingMedium) * root.carScale) }
    Binding { target: realMap.item; property: "creditVMargin"; when: realMap.status === Loader.Ready
              value: Math.round(root.height - (root.freeY + root.freeH - Theme.paddingSmall) * root.carScale) }

    // Games for a parked car: DoomGame pauses whenever its pane isn't showing.
    onActiveAppChanged: if (root.gamesSrc) root.gamesSrc.setShown(root.activeApp === "games")

    // ------------------------------------------------------------------ the UI
    SilicaControl {
        id: ui
        width: root.uiW; height: root.uiH
        scale: root.carScale
        transformOrigin: Item.TopLeft
        palette.colorScheme: root.night ? Theme.LightOnDark : Theme.DarkOnLight

        // A finger on the map: a drag moves it (the car's marker stays on
        // its road, and a button comes up to go back to it), a long press
        // picks the place under it. A tap in split view expands the map; on
        // the full map it puts the buttons away or brings them back (mapBare),
        // or chooses a route of the preview.
        MouseArea {
            id: mapTouch
            objectName: "mapTouch"
            x: root.freeX; y: root.freeY; width: root.freeW; height: root.freeH
            enabled: root.onDash && !root.searching && !root.showQueue
            property real lastX: 0
            property real lastY: 0
            property bool moved: false
            property bool held: false
            // this area's units -> the map's pixels
            function mx(v) { return (mapTouch.x + v) * root.carScale }
            function my(v) { return (mapTouch.y + v) * root.carScale }
            onPressed: { lastX = mouse.x; lastY = mouse.y; moved = false; held = false }
            onPositionChanged: {
                if (!pressed || !root.navMap || held) return
                if (!moved && Math.abs(mouse.x - lastX) < Theme.startDragDistance
                           && Math.abs(mouse.y - lastY) < Theme.startDragDistance) return
                moved = true
                root.navMap.panBy(mx(lastX), my(lastY), mx(mouse.x), my(mouse.y))
                lastX = mouse.x; lastY = mouse.y
            }
            onPressAndHold: {
                if (moved || !root.navMap || root.navMap.previewing) return
                held = true
                root.mapExpanded = true
                root.navMap.dropPin(mx(mouse.x), my(mouse.y))
            }
            onClicked: {
                if (moved || held) return
                if (!root.mapExpanded) root.mapExpanded = true
                else if (root.navMap && root.navMap.previewing) root.navMap.previewTapAt(mx(mouse.x), my(mouse.y))
                // a near miss on a button (between two of them, or on the
                // card around them) is not a tap on the map
                else if (!root.mapControls || !mapChrome.childAt(mouse.x, mouse.y)) root.mapBare = !root.mapBare
            }
        }

        MapChrome {
            id: mapChrome
            car: root
            visible: root.onDash && !root.searching && !root.showQueue
            x: root.freeX; y: root.freeY; width: root.freeW; height: root.freeH
            Behavior on width { NumberAnimation { duration: 220; easing.type: Easing.InOutQuad } }
            Behavior on height { NumberAnimation { duration: 220; easing.type: Easing.InOutQuad } }
        }

        NowPlaying {
            car: root
            visible: root.onDash && !root.searching && !root.showQueue && height > 0
            x: root.medX; y: root.medY; width: root.medW; height: root.medH
            Behavior on x { NumberAnimation { duration: 220; easing.type: Easing.InOutQuad } }
            Behavior on y { NumberAnimation { duration: 220; easing.type: Easing.InOutQuad } }
            Behavior on width { NumberAnimation { duration: 220; easing.type: Easing.InOutQuad } }
            Behavior on height { NumberAnimation { duration: 220; easing.type: Easing.InOutQuad } }
        }

        // The panes are built the first time they are opened and then kept.
        PaneLoader {
            shown: root.activeApp === "apps"
            x: root.cx; y: root.cy; width: root.cw; height: root.ch
            sourceComponent: Component { AppsPane { car: root } }
        }
        PaneLoader {
            shown: root.activeApp === "settings"
            x: root.cx; y: root.cy; width: root.cw; height: root.ch
            sourceComponent: Component { SettingsPane { car: root } }
        }
        PaneLoader {
            shown: root.activeApp === "phone"
            x: root.cx; y: root.cy; width: root.cw; height: root.ch
            sourceComponent: Component { PhonePane { car: root } }
        }
        // Games for a parked car (GameScreen.qml). Unloaded when left.
        Loader {
            active: root.activeApp === "games" && root.cw > 0 && root.ch > 0
            visible: active
            x: root.cx; y: root.cy; width: root.cw; height: root.ch
            sourceComponent: Component { GameScreen { car: root } }
            onStatusChanged: if (status === Loader.Error) root.mlog("games pane failed to load")
        }
        PaneLoader {
            shown: root.searching
            x: root.cx; y: root.cy; width: root.cw; height: root.ch
            sourceComponent: Component { SearchPane { car: root } }
        }
        PaneLoader {
            shown: root.showQueue
            x: root.cx; y: root.cy; width: root.cw; height: root.ch
            sourceComponent: Component { QueuePane { car: root } }
        }

        CallBar {
            car: root
            visible: root.callOff > 0
            x: root.cx; y: root.cy - root.callBarH; width: root.cw; height: root.callBarH
        }

        CarRail {
            car: root
            x: root.railX; y: root.railY; width: root.railW; height: root.railH
        }

        // Any touch puts off the way back to the map (narrowSplit); the
        // touch itself goes on to what is under it.
        MouseArea {
            anchors.fill: parent
            enabled: backToMap.running
            onPressed: { backToMap.restart(); mouse.accepted = false }
        }
    }
}
