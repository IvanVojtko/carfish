import QtQuick 2.6
import QtPositioning 5.0

// Stills of the car screen without a car: wraps CarMain, feeds it sample
// data (a player, contacts, calls, lights) and a fixed GPS position in
// Helsinki, walks through the states in `plan` and saves one PNG per state
// with carScreen.snapshot(). Run by carshots.sh on a phone or the emulator:
//   carfish --headless --preview --preview-size WxH --car-qml CarShots.qml
// The plan and the look come from shots.json beside this file.
//
// The sample position matters: with the real GPS left on, the map would show
// (and route from) where the phone is. The scene refuses to go on when it
// cannot switch the map to the NMEA file.
Item {
    id: scene
    // The Controller sets this on the scene root; CarMain's own self-test
    // (which routes from the last real position) must not run here.
    property bool previewTest: false

    property var plan: []          // state names, in order
    property int uiScale: 100      // the car Settings' size, for the stills
    property string tag: ""        // file name prefix, e.g. "wide-night"
    property int step: -1
    property bool gpsReady: false
    readonly property var map: main.navMap

    function log(s) { carScreen.log("shots: " + s) }

    // ------------------------------------------------------------ sample data
    QtObject {
        id: player
        property bool hasPlayer: true
        property bool playing: true
        property string title: "Golden Hour"
        property string artist: "Sailfish FM"
        property string album: "Drive playlist"
        property string artUrl: Qt.resolvedUrl("cover.png")
        property double position: 84
        property double duration: 222
        property double progress: position / duration
        property bool canSeek: true
        function seek(s) { position = s }
        property bool hasTrackList: true
        property bool hasQueue: true
        property var queue: [
            { id: "1", title: "Northern Lights", artist: "Aurora Drive", album: "", current: false },
            { id: "2", title: "Golden Hour", artist: "Sailfish FM", album: "", current: true },
            { id: "3", title: "Harbour Mornings", artist: "The Jollas", album: "", current: false },
            { id: "4", title: "Open Road", artist: "Aurora Drive", album: "", current: false },
            { id: "5", title: "Sea Fog", artist: "Kaisa and the Ferrymen", album: "", current: false },
            { id: "6", title: "Last Tram Home", artist: "The Jollas", album: "", current: false },
            { id: "7", title: "Granite", artist: "Suomenlinna", album: "", current: false }
        ]
        function playPause() { playing = !playing }
        function next() {}
        function previous() {}
        function refreshQueue() {}
        function goToTrack(id) {}
    }
    QtObject {
        id: noPlayer
        property bool hasPlayer: false
        property bool playing: false
        property string title: ""
        property string artist: ""
        property string album: ""
        property string artUrl: ""
        property double position: 0
        property double duration: 0
        property double progress: 0
        property bool canSeek: false
        property bool hasTrackList: false
    }
    QtObject {
        id: phoneBook
        signal callChanged()
        property var allContacts: [
            { name: "Aino Virtanen", number: "040 555 0123", label: "Mobile", initials: "AV" },
            { name: "Eero Mäkinen", number: "050 555 0147", label: "Mobile", initials: "EM" },
            { name: "Helmi Korhonen", number: "044 555 0162", label: "Work", initials: "HK" },
            { name: "Ilmari Laine", number: "09 555 0188", label: "Home", initials: "IL" },
            { name: "Kaisa Nieminen", number: "045 555 0110", label: "Mobile", initials: "KN" },
            { name: "Onni Heikkinen", number: "040 555 0175", label: "Mobile", initials: "OH" },
            { name: "Sanni Koskinen", number: "050 555 0131", label: "Work", initials: "SK" },
            { name: "Väinö Järvinen", number: "044 555 0199", label: "Mobile", initials: "VJ" }
        ]
        property var contacts: allContacts
        property var recents: [
            { name: "Aino Virtanen", number: "040 555 0123", known: true, incoming: true, missed: false, initials: "AV", whenText: "10:52" },
            { name: "Eero Mäkinen", number: "050 555 0147", known: true, incoming: false, missed: false, initials: "EM", whenText: "9:15" },
            { name: "09 555 0100", number: "09 555 0100", known: false, incoming: true, missed: true, initials: "#", whenText: "Yesterday" },
            { name: "Helmi Korhonen", number: "044 555 0162", known: true, incoming: true, missed: false, initials: "HK", whenText: "Yesterday" },
            { name: "Kaisa Nieminen", number: "045 555 0110", known: true, incoming: false, missed: false, initials: "KN", whenText: "Tue" },
            { name: "Onni Heikkinen", number: "040 555 0175", known: true, incoming: true, missed: true, initials: "OH", whenText: "Mon" }
        ]
        property string query: ""
        property bool hasCall: false
        property string callNumber: ""
        property string callName: ""
        property string callStatus: ""
        property bool incoming: false
        property bool connected: false
        property int callDuration: 0
        property bool muted: false
        function refresh() {}
        function setQuery(q) {
            query = q
            var f = q.toLowerCase()
            contacts = allContacts.filter(function(c) { return c.name.toLowerCase().indexOf(f) >= 0 })
        }
        function dial(n) { ring(n, "", false) }
        function answer() { incoming = false; connected = true; callChanged() }
        function hangup() { hasCall = false; incoming = false; connected = false; callChanged() }
        function toggleMute() { muted = !muted; callChanged() }
        function sendDtmf(t) {}
        function ring(number, name, inbound) {
            callNumber = number; callName = name
            incoming = inbound; connected = false; muted = false
            callStatus = inbound ? "Incoming call" : "Calling…"
            callDuration = 0; hasCall = true
            callChanged()
        }
    }
    QtObject {
        id: sampleApps
        function launch(id) {}
        property var apps: [
            { id: "browser", name: "Browser", android: false, icon: "icon-launcher-browser" },
            { id: "calculator", name: "Calculator", android: false, icon: "icon-launcher-calculator" },
            { id: "calendar", name: "Calendar", android: false, icon: "icon-launcher-calendar" },
            { id: "camera", name: "Camera", android: false, icon: "icon-launcher-camera" },
            { id: "clock", name: "Clock", android: false, icon: "icon-launcher-clock" },
            { id: "documents", name: "Documents", android: false, icon: "icon-launcher-office" },
            { id: "email", name: "Email", android: false, icon: "icon-launcher-email" },
            { id: "gallery", name: "Gallery", android: false, icon: "icon-launcher-gallery" },
            { id: "maps", name: "Maps", android: false, icon: "icon-launcher-map" },
            { id: "media", name: "Media", android: false, icon: "icon-launcher-mediaplayer" },
            { id: "messages", name: "Messages", android: false, icon: "icon-launcher-messaging" },
            { id: "notes", name: "Notes", android: false, icon: "icon-launcher-notes" },
            { id: "people", name: "People", android: false, icon: "icon-launcher-people" },
            { id: "phone", name: "Phone", android: false, icon: "icon-launcher-phone" },
            { id: "podcasts", name: "Podcasts", android: true, icon: "" },
            { id: "radio", name: "Radio", android: true, icon: "" },
            { id: "settings", name: "Settings", android: false, icon: "icon-launcher-settings" },
            { id: "store", name: "Store", android: false, icon: "icon-launcher-store" },
            { id: "weather", name: "Weather", android: false, icon: "icon-launcher-weather" }
        ]
    }
    QtObject {
        id: lights
        property bool found: true
        property string name: "LEDCAR-01"
        property string state: "connected"
        property bool on: true
        property color color: "#00d5ff"
        property int brightness: 60
        function setOn(v) { on = v }
        function setColor(c) { color = c; on = true }
        function setBrightness(b) { brightness = b }
    }

    QtObject {
        id: signalAndBattery
        property var sims: [ { slot: 1, service: true, bars: 4 }, { slot: 2, service: true, bars: 2 } ]
        property int battery: 76
        property bool charging: false
    }

    CarMain {
        id: main
        anchors.fill: parent
        mediaSrc: player
        statusSrc: signalAndBattery
        phoneSrc: phoneBook
        ledsSrc: lights
        appsSrc: sampleApps
        // A destination still waiting from the phone UI would be routed to
        // from the real position: not before the sample position is in place
        // (and then it is dropped, see boot).
        acceptSent: false
    }

    // ------------------------------------------------------------- the walk
    // shots.json: { "tag": "wide-night", "night": true, "rhd": false,
    //               "rail": "auto", "settle": 2500, "plan": ["drive", "map", ...] }
    Component.onCompleted: {
        var xhr = new XMLHttpRequest()
        xhr.onreadystatechange = function() {
            if (xhr.readyState !== XMLHttpRequest.DONE) return
            var cfg = {}
            try { cfg = JSON.parse(xhr.responseText) } catch (e) { log("no shots.json: " + e) }
            scene.plan = cfg.plan || [ "drive" ]
            scene.tag = cfg.tag || "shot"
            scene.uiScale = cfg.uiScale || 100
            main.themeOverride = cfg.night === false ? 0 : 1
            carScreen.rightHandDrive = cfg.rhd === true
            carScreen.railSide = cfg.rail || "auto"
            settle.interval = cfg.settle || 2500
            boot.start()
        }
        xhr.open("GET", Qt.resolvedUrl("shots.json"))
        xhr.send()
    }

    // Switch the map's PositionSource to the NMEA file before anything else.
    Timer {
        id: boot; interval: 300; repeat: true
        property int tries: 0
        onTriggered: {
            if (!scene.map) { if (++tries > 100) { log("FAILED: no map"); stop() } return }
            stop()
            var src = null, res = scene.map.resources
            for (var i = 0; i < res.length; i++)
                if (res[i] && res[i].nmeaSource !== undefined && res[i].updateInterval !== undefined) src = res[i]
            if (!src) { log("FAILED: the map's GPS source was not found; not continuing"); return }
            src.active = false
            src.nmeaSource = Qt.resolvedUrl("drive.nmea")
            src.active = true
            // sample saved places and car state (kept in this device's settings)
            carScreen.setPlace("home", "Töölönkatu 10, Helsinki", 60.1790, 24.9240)
            carScreen.setPlace("work", "Keilaniementie 1, Espoo", 60.1757, 24.8280)
            carScreen.addRecentPlace("Pasila railway station, Ratapihantie 6, Helsinki", 60.1989, 24.9335)
            carScreen.addRecentPlace("Kamppi Center, Urho Kekkosen katu 1, Helsinki", 60.1690, 24.9320)
            carScreen.addRecentPlace("Hakaniemi Market Hall, Hämeentie 1, Helsinki", 60.1790, 24.9510)
            carScreen.setEnergy(72, 209, true, false)
            carScreen.speedTolerance = 5
            carScreen.hidePlayer = false
            carScreen.takeSentDestination()
            main.acceptSent = true
            carScreen.uiScale = scene.uiScale
            waitFix.start()
        }
    }
    Timer {
        id: waitFix; interval: 500; repeat: true
        property int tries: 0
        onTriggered: {
            if (scene.map.speedKmh < 0 && ++tries < 40) return
            stop()
            if (scene.map.speedKmh < 0) { log("FAILED: no simulated GPS fix; not continuing"); return }
            scene.gpsReady = true
            log("simulated GPS running; plan " + scene.plan.join(","))
            scene.next()
        }
    }

    function next() {
        scene.step++
        if (scene.step >= scene.plan.length) {
            carScreen.uiScale = 100
            carScreen.rightHandDrive = false   // not left mirrored for the next run
            carScreen.railSide = "auto"
            carScreen.trafficSlowOnly = false
            carScreen.hidePlayer = false
            log("DONE"); return
        }
        if (scene.plan[scene.step] === "taps") {
            // from a clean start: no call or petrol car left over from a still before
            carScreen.setEnergySource(true, false)
            carScreen.hidePlayer = false
            if (phoneBook.hasCall) phoneBook.hangup()
            main.searching = false; main.showQueue = false; main.mapBare = false
            scene.tapAt = -1; tapper.start(); return
        }
        scene.apply(scene.plan[scene.step])
        settle.restart()
    }

    // ------------------------------------------------------- the tap test
    // "taps" in the plan: use the UI the way the car's touch screen does
    // (carScreen.tap sends the same events) and check that it reacts.
    function tapItem(name, fx, fy) {
        var it = scene.find(main, name)
        if (!it) { log("tap: no item " + name); return }
        // scrolled out of view (a tall settings list): bring it in first
        var f = it.parent
        while (f && !(f.contentY !== undefined && f.contentHeight !== undefined && f.contentItem)) f = f.parent
        if (f) {
            var at = it.mapToItem(f.contentItem, 0, 0)
            if (at.y < f.contentY || at.y + it.height > f.contentY + f.height)
                f.contentY = Math.max(0, Math.min(Math.max(0, f.contentHeight - f.height),
                                                  at.y - (f.height - it.height) / 2))
        }
        var p = it.mapToItem(scene, it.width * (fx === undefined ? 0.5 : fx), it.height * (fy === undefined ? 0.5 : fy))
        carScreen.tap(p.x, p.y)
    }
    function phonePane() { return scene.find(main, "PhonePane") }
    // A point of the map's touch area, as fractions of it, in frame pixels.
    function mapPoint(fx, fy) {
        var it = scene.find(main, "mapTouch")
        return it.mapToItem(scene, it.width * fx, it.height * fy)
    }
    readonly property var tapSteps: [
        { name: "rail: settings", act: function() { tapItem("rail-settings") },
          ok: function() { return main.activeApp === "settings" } },
        { name: "switch: day", act: function() { tapItem("opt-day", 0.2) },
          ok: function() { return carScreen.themeMode === "day" } },
        { name: "switch: automatic", act: function() { tapItem("opt-auto", 0.2) },
          ok: function() { return carScreen.themeMode === "auto" } },
        // the menu bar moves at once
        { name: "switch: menu bar on top", act: function() { tapItem("menubar-top", 0.2) },
          ok: function() { return carScreen.railSide === "top" && main.railSide === "top"
                                  && scene.find(main, "rail-settings").mapToItem(main, 0, 0).y < 1 } },
        { name: "menu bar: back to automatic", act: function() { tapItem("menubar-auto", 0.2) },
          ok: function() { return carScreen.railSide === "auto" } },
        { name: "slider: brightness", act: function() { tapItem("brightness", 0.3, 0.45) },
          ok: function() { return lights.brightness > 5 && lights.brightness < 50 } },
        { name: "slider: size", act: function() { tapItem("uiScale", 0.75, 0.45) },
          ok: function() { return carScreen.uiScale >= 110 && carScreen.uiScale <= 125 } },
        { name: "size: back to 100", act: function() { carScreen.uiScale = 100 },
          ok: function() { return carScreen.uiScale === 100 } },
        { name: "slider: speed tolerance", act: function() { tapItem("speedTolerance", 0.5, 0.45) },
          ok: function() { return carScreen.speedTolerance >= 8 && carScreen.speedTolerance <= 12 } },
        // shown only with a traffic key; any will do for the switch
        { name: "traffic: the switch comes with a key", act: function() { carScreen.trafficSlowOnly = false; carScreen.trafficKey = "test" },
          ok: function() { return scene.find(main, "trafficSlowOnly").visible } },
        { name: "switch: only slow traffic", act: function() { tapItem("trafficSlowOnly", 0.2, 0.4) },
          ok: function() { return carScreen.trafficSlowOnly === true } },
        { name: "switch: all traffic again", act: function() { tapItem("trafficSlowOnly", 0.2, 0.4) },
          ok: function() { var off = carScreen.trafficSlowOnly === false; carScreen.trafficKey = ""; return off } },
        { name: "switch: avoid tolls", act: function() { carScreen.routeAvoid = ""; tapItem("avoid-toll", 0.2, 0.4) },
          ok: function() { return carScreen.routeAvoid === "toll" } },
        { name: "switch: avoid ferries too", act: function() { tapItem("avoid-ferry", 0.2, 0.4) },
          ok: function() { return carScreen.routeAvoid === "toll,ferry" } },
        { name: "avoid: back to nothing", act: function() { carScreen.routeAvoid = "" },
          ok: function() { return carScreen.routeAvoid === "" } },
        { name: "switch: lights off", act: function() { tapItem("lightsOn", 0.2, 0.3) },
          ok: function() { return lights.on === false } },
        { name: "rail: phone", act: function() { tapItem("rail-phone") },
          ok: function() { return main.activeApp === "phone" } },
        { name: "tab: keypad", act: function() { tapItem("tab-keypad") },
          ok: function() { return phonePane().tab === "keypad" } },
        { name: "keypad: 5", act: function() { phonePane().dialBuffer = ""; tapItem("dialKeys", 0.5, 0.375) },
          ok: function() { return phonePane().dialBuffer === "5" } },
        { name: "tab: contacts", act: function() { tapItem("tab-contacts") },
          ok: function() { return phonePane().tab === "contacts" } },
        { name: "rail: maps", act: function() { if (main.navigating) scene.map.clearRoute(); tapItem("rail-maps") },
          ok: function() { return main.activeApp === "maps" && main.mapExpanded } },
        // the map alone: the player comes with its button, goes with a tap
        { name: "player: the bar is there by default", act: function() {},
          ok: function() { return main.medH > 0 && !!scene.find(main, "nowPlaying") } },
        { name: "player: settings", act: function() { tapItem("rail-settings") },
          ok: function() { return main.activeApp === "settings" } },
        { name: "player: hide it", act: function() { tapItem("hidePlayer", 0.2, 0.3) },
          ok: function() { return carScreen.hidePlayer === true } },
        { name: "player: the map alone", ticks: 2, act: function() { tapItem("rail-maps") },
          ok: function() { return main.freeH === main.ch && main.freeW === main.cw && !scene.find(main, "nowPlaying") } },
        { name: "player: its button shows it", ticks: 2, act: function() { tapItem("rail-media") },
          ok: function() { return !main.mapExpanded && main.activeApp === "media" && !!scene.find(main, "nowPlaying") } },
        { name: "player: a tap on the map hides it", ticks: 2, act: function() { tapItem("mapTouch", 0.6, 0.45) },
          ok: function() { return main.mapExpanded && main.activeApp === "maps" && !scene.find(main, "nowPlaying") } },
        { name: "player: the bar is back", ticks: 2, act: function() { carScreen.hidePlayer = false; main.openApp("maps") },
          ok: function() { return main.mapExpanded && main.medH > 0 && !!scene.find(main, "nowPlaying") } },
        // a call rings over the map: the bar, not the Phone pane
        { name: "call: rings over the map", act: function() { phoneBook.ring("040 555 0123", "Aino Virtanen", true) },
          ok: function() { return main.activeApp === "maps" && !!scene.find(main, "callAnswer") } },
        { name: "call bar: answer", act: function() { tapItem("callAnswer") },
          ok: function() { return phoneBook.connected && !!scene.find(main, "callMute") } },
        { name: "call bar: mute", act: function() { tapItem("callMute") },
          ok: function() { return phoneBook.muted } },
        { name: "call bar: opens the phone", act: function() { tapItem("callOpen", 0.2) },
          ok: function() { return main.activeApp === "phone" && !scene.find(main, "callBar") } },
        { name: "call: back on the map", act: function() { tapItem("rail-maps") },
          ok: function() { return main.activeApp === "maps" && !!scene.find(main, "callHangup") } },
        { name: "call bar: hang up", act: function() { tapItem("callHangup") },
          ok: function() { return !phoneBook.hasCall && !scene.find(main, "callBar") } },
        // the map under a finger: drag, back to the car, long press, routes
        { name: "map: drag", ticks: 2, act: function() {
              var a = mapPoint(0.6, 0.5), b = mapPoint(0.4, 0.62)
              carScreen.swipe(a.x, a.y, b.x, b.y, 500)
              scene.fingerUpAt = Date.now() + 700 },
          ok: function() { return Date.now() > scene.fingerUpAt && scene.map.panned
                                  && !!scene.find(main, "recenter") } },
        { name: "map: back to the car", act: function() { tapItem("recenter") },
          ok: function() { return !scene.map.panned && !scene.find(main, "recenter") } },
        { name: "map: long press", ticks: 3, act: function() {
              var p = mapPoint(0.7, 0.4); carScreen.hold(p.x, p.y, 1100)
              scene.fingerUpAt = Date.now() + 1300 },
          // (not before the finger is up again: the next step taps)
          ok: function() { return Date.now() > scene.fingerUpAt && scene.map.pin !== null
                                  && !!scene.find(main, "pinCard") } },
        { name: "pin: route", ticks: 12, act: function() { tapItem("pinGo") },
          ok: function() { return scene.map.previewing && scene.map.previewRoutes.length > 0
                                  && scene.map.pin === null && scene.map.previewAuto } },
        { name: "preview: tap a route", act: function() { tapItem("previewRoute0", 0.5, 0.5) },
          ok: function() { return scene.map.previewing && !scene.map.previewAuto } },
        { name: "preview: start", ticks: 2, act: function() { tapItem("previewStart") },
          ok: function() { return main.navigating && !scene.map.previewing && !scene.map.panned } },
        // now playing during a route: on a small screen the map comes back
        // by itself (20 s after the last touch), elsewhere the split stays
        { name: "route: now playing", act: function() { tapItem("rail-media") },
          ok: function() { return !main.mapExpanded } },
        { name: "route: pause there", act: function() { player.playing = true; tapItem("playPause") },
          ok: function() { return player.playing === false } },
        { name: "route: back to the map by itself", ticks: 26, act: function() {},
          ok: function() { return main.narrowSplit ? (main.mapExpanded && main.activeApp === "maps")
                                                   : !main.mapExpanded } },
        { name: "route: the map again", act: function() { tapItem("rail-maps") },
          ok: function() { return main.mapExpanded } },
        // the trip's third button: chargers for an electric car, else petrol
        { name: "route: chargers", ticks: 2, act: function() { tapItem("trip-stations") },
          ok: function() { return main.searching && main.nearby === "charging" } },
        { name: "route: back from them", ticks: 2, act: function() { main.searching = false; carScreen.setEnergySource(false, true) },
          ok: function() { return main.nearby === "" && main.stationKind === "fuel" && !main.mayCharge } },
        { name: "route: petrol stations", ticks: 2, act: function() { tapItem("trip-stations") },
          ok: function() { return main.searching && main.nearby === "fuel" } },
        { name: "route: a car that does not say", ticks: 2, act: function() { main.searching = false; carScreen.setEnergySource(false, false) },
          ok: function() { return main.stationKind === "fuel" && main.mayCharge } },
        // the buttons go with a tap on the map, the cards take their place
        { name: "buttons: a tap puts them away", ticks: 2, act: function() {
              scene.cardAt = scene.find(main, "tripCard").x; tapItem("mapTouch", 0.7, 0.45) },
          ok: function() { return main.mapBare && !scene.find(main, "zoomPill") && !scene.find(main, "mapButtons")
                                  && !scene.find(main, "trip-clear") && !!scene.find(main, "turnCard")
                                  && (scene.find(main, "tripCard").x < scene.cardAt) !== main.rhd } },
        { name: "buttons: away, the map dragged", ticks: 3, act: function() {
              var a = mapPoint(0.7, 0.5), b = mapPoint(0.6, 0.6)
              carScreen.swipe(a.x, a.y, b.x, b.y, 500)
              scene.fingerUpAt = Date.now() + 700 },
          ok: function() { return Date.now() > scene.fingerUpAt && scene.map.panned && main.mapBare
                                  && !!scene.find(main, "recenter") } },
        { name: "buttons: away, back to the car", act: function() { tapItem("recenter") },
          ok: function() { return !scene.map.panned && main.mapBare } },
        { name: "buttons: there beside now playing", ticks: 2, act: function() { tapItem("rail-media") },
          ok: function() { return !main.mapExpanded && !!scene.find(main, "zoomPill") } },
        { name: "buttons: still away on the full map", ticks: 2, act: function() { tapItem("rail-maps") },
          ok: function() { return main.mapExpanded && !scene.find(main, "zoomPill") } },
        { name: "buttons: a tap brings them back", ticks: 2, act: function() { tapItem("mapTouch", 0.7, 0.45) },
          ok: function() { return !main.mapBare && !!scene.find(main, "zoomPill") && !!scene.find(main, "trip-clear")
                                  && scene.find(main, "tripCard").x === scene.cardAt } },
        { name: "buttons: a near miss leaves them", ticks: 1, act: function() { tapItem("tripCard", 0.97, 0.06) },
          ok: function() { return !main.mapBare && main.navigating } },
        { name: "route: overview", act: function() { tapItem("overview") },
          ok: function() { return scene.map.panned && scene.map._flatView } },
        { name: "route: back to the car", act: function() { tapItem("recenter") },
          ok: function() { return !scene.map.panned && !scene.map._flatView } },
        { name: "route: end", act: function() { tapItem("trip-clear") },
          ok: function() { return !main.navigating } },
        // the place under the finger stays under it: north-up, then turned and tilted
        { name: "drag: north-up, on the spot", act: function() { scene.dragCheck() },
          ok: function() { return scene.dragOff >= 0 && scene.dragOff < 3 } },
        { name: "map: 3D", ticks: 3, act: function() {
              scene.map.recenter(); carScreen.mapHeadingUp = true; carScreen.mapTilt = true },
          ok: function() { return scene.map._tilted && scene.map._tiltDeg > scene.map._tiltMax - 1 } },
        { name: "drag: 3D, on the spot", act: function() { scene.dragCheck() },
          ok: function() { return scene.dragOff >= 0 && scene.dragOff < 3 && scene.map._tilted } },
        { name: "map: north-up again", ticks: 3, act: function() {
              scene.map.recenter(); carScreen.mapTilt = false; carScreen.mapHeadingUp = false },
          ok: function() { return !scene.map.panned && scene.map._tiltDeg < 1 } },
        // a destination sent from the phone shows its routes here
        { name: "phone: destination", ticks: 12, act: function() {
              carScreen.sendDestination("Kamppi Center, Urho Kekkosen katu 1, Helsinki", 60.1690, 24.9320) },
          ok: function() { return scene.map.previewing && scene.map.previewRoutes.length > 0
                                  && carScreen.sentDestination.label === undefined } },
        { name: "preview: cancel", act: function() { tapItem("previewCancel") },
          ok: function() { return !scene.map.previewing && !scene.map.panned && !main.navigating } },
        { name: "where to", act: function() { tapItem("whereTo") },
          ok: function() { return main.searching } },
        { name: "query line", act: function() { tapItem("searchQuery", 0.3) },
          ok: function() { return !!scene.find(main, "key-k") && scene.find(main, "key-k").visible } },
        { name: "key: k", act: function() { tapItem("key-k") },
          ok: function() { return main.searchText === "k" } },
        // the Search key puts the keyboard away for the list (it stays where
        // it sits beside the list); the query line brings it back
        { name: "key: search", act: function() { tapItem("key-action") },
          ok: function() { var sp = scene.find(main, "SearchPane")
                           return sp.beside ? !!scene.find(main, "key-k") : !scene.find(main, "key-k") } },
        { name: "query line again", act: function() { tapItem("searchQuery", 0.3) },
          ok: function() { return !!scene.find(main, "key-k") } },
        { name: "key: backspace", act: function() { tapItem("key-backspace") },
          ok: function() { return main.searchText === "" } },
        { name: "cancel", act: function() { tapItem("searchCancel") },
          ok: function() { return !main.searching } },
        { name: "bar: back to split", act: function() { tapItem("nowPlaying", 0.4) },
          ok: function() { return !main.mapExpanded } },
        { name: "slider: seek", act: function() { player.position = 84; tapItem("seek", 0.75) },
          ok: function() { return player.position > 150 && player.position < 185 } },
        { name: "play / pause", act: function() { player.playing = true; tapItem("playPause") },
          ok: function() { return player.playing === false } },
        { name: "rail: apps", act: function() { tapItem("rail-apps") },
          ok: function() { return main.activeApp === "apps" } }
    ]
    // Drags the map (as a finger would, through TileMap.panBy) and measures
    // how far the place that was under the finger is from the finger after.
    property real dragOff: -1
    function dragCheck() {
        var a = mapPoint(0.5, 0.6), b = mapPoint(0.38, 0.72)
        var before = scene.map.coordAt(a.x, a.y)
        scene.map.panBy(a.x, a.y, b.x, b.y)
        scene.dragOff = before.distanceTo(scene.map.coordAt(b.x, b.y))
        log("drag: the place under the finger is " + scene.dragOff.toFixed(2) + " m off after it")
    }
    property int tapAt: -1
    property int tapFails: 0
    property double fingerUpAt: 0
    property real cardAt: 0        // where the trip card was, with the buttons there
    property int tapWaited: 0
    Timer {
        id: tapper; interval: 900; repeat: true
        onTriggered: {
            if (scene.tapAt >= 0) {
                var prev = scene.tapSteps[scene.tapAt], good = false
                try { good = prev.ok() } catch (e) { scene.log("tap check threw: " + e) }
                // a step that takes its time (a long press, a route on its
                // way) is looked at again, up to `ticks` times
                if (!good && ++scene.tapWaited < (prev.ticks || 1)) return
                scene.tapWaited = 0
                if (!good) scene.tapFails++
                scene.log("tap " + (good ? "PASS " : "FAIL ") + prev.name)
            }
            scene.tapAt++
            if (scene.tapAt >= scene.tapSteps.length) {
                stop()
                scene.log("taps: " + (scene.tapSteps.length - scene.tapFails) + " of " + scene.tapSteps.length + " passed")
                player.playing = true; player.position = 84; lights.on = true; lights.brightness = 60
                carScreen.speedTolerance = 5
                advance.restart()
                return
            }
            try { scene.tapSteps[scene.tapAt].act() } catch (e2) { scene.log("tap act threw: " + e2) }
        }
    }
    Timer {
        id: settle
        onTriggered: {
            var st = scene.plan[scene.step]
            // A route still on its way: wait for it (a few times).
            if (scene.wantsRoute(st) && !main.navigating && ++scene.waits < 8) {
                if (scene.waits % 3 === 0) scene.startRoute() // the router did not answer: ask again
                restart(); return
            }
            // a preview's routes, a dropped pin's name
            if (((st === "preview" && scene.map.previewBusy) || (st === "pin" && scene.map.pin
                                                                 && scene.map.pin.title === "Dropped pin"))
                    && ++scene.waits < 6) {
                restart(); return
            }
            scene.waits = 0
            scene.dress(st)
            shoot.restart()
        }
    }
    property int waits: 0
    Timer {
        id: shoot; interval: 900
        onTriggered: {
            var name = scene.tag + "-" + scene.plan[scene.step]
            if (typeof carScreen.snapshot === "function") {
                carScreen.snapshot(name)   // the next state waits for snapshotSaved
            } else {
                scene.log("no snapshot(): holding " + name)
            }
        }
    }
    Timer { id: advance; interval: 300; onTriggered: scene.next() }
    Connections {
        target: carScreen
        onSnapshotSaved: advance.restart()
    }

    function wantsRoute(st) {
        return st === "drive" || st === "nav" || st === "nav-plain" || st === "speeding" || st === "roundabout"
               || st === "nav-bare" || st === "roundabout-bare" || st === "panned-bare"
               || st === "panned" || st === "overview" || st === "call-banner" || st === "call-bar"
               || st === "stop-asking" || st === "stop-failed"
    }

    function startRoute() {
        if (main.navigating) return
        scene.map.navigateTo(QtPositioning.coordinate(60.1989, 24.9335), "Pasila railway station")
    }

    // Put the UI into a state. Everything goes through what a user could do
    // (CarMain's own state and functions), plus the sample backends.
    function apply(st) {
        main.searching = false; main.searchText = ""; main.showQueue = false
        main.nearby = ""; main.pickPlace = ""
        main.mapBare = /-bare$/.test(st)   // the map's buttons put away by a tap
        carScreen.hidePlayer = st === "nav-noplayer" || st === "media-noplayer" || st === "settings-player"
        // an electric car, but for the states of a petrol one
        carScreen.setEnergySource(!/-petrol$/.test(st), /-petrol$/.test(st))
        main.mediaSrc = player
        if (phoneBook.hasCall) phoneBook.hangup()
        scene.restoreStep()
        if (scene.router) { scene.map.routingUrl = scene.router; scene.router = "" }
        scene.map.tripBusy = false; scene.map.tripFailed = false; scene.map.resumeDest = null
        if (scene.map.previewing) scene.map.cancelPreview()
        scene.map.clearPin()
        if (scene.map.panned) scene.map.recenter()
        // Live traffic from saved tiles (carshots.sh, TRAFFIC=): a key only so
        // that the button and the switch show, never sent anywhere.
        var traffic = st === "traffic" || st === "traffic-slow" || st === "settings-traffic"
        scene.map.trafficTiles = traffic ? String(Qt.resolvedUrl(".")).replace(/\/$/, "") : ""
        carScreen.trafficSlowOnly = st === "traffic-slow" || st === "settings-traffic"
        carScreen.trafficEnabled = true
        carScreen.trafficKey = traffic ? "stills" : ""
        if (st === "drive") { main.openApp("media"); startRoute() }
        else if (st === "nav" || st === "speeding" || st === "roundabout"
                 || st === "nav-bare" || st === "roundabout-bare" || st === "panned-bare") { main.openApp("maps"); startRoute() }
        else if (st === "stop-asking" || st === "stop-failed") { main.openApp("maps"); startRoute() }
        // after the charger: the way on, with no routing server in reach
        else if (st === "continue-failed") {
            if (main.navigating) scene.map.clearRoute()
            main.openApp("maps")
            scene.map.resumeDest = { coord: QtPositioning.coordinate(60.2934, 25.0378),
                                     label: "Tikkurila railway station, Ratatie 11, Vantaa" }
            scene.cutRouter()
            scene.map.resumeTrip()
        }
        else if (st === "nav-plain") { main.openApp("maps"); startRoute() }
        else if (st === "map" || st === "map-bare") { if (main.navigating) scene.map.clearRoute(); main.openApp("maps") }
        else if (st === "traffic" || st === "traffic-slow") {
            if (main.navigating) scene.map.clearRoute()
            main.openApp("maps")
            scene.map.zoom = 15      // the level the saved tiles are for
        }
        else if (st === "panned" || st === "overview") { main.openApp("maps"); startRoute() }
        else if (st === "preview") {
            if (main.navigating) scene.map.clearRoute()
            main.previewPlace(QtPositioning.coordinate(60.2934, 25.0378),
                              "Tikkurila railway station, Ratatie 11, Vantaa", false)
        }
        else if (st === "pin") {
            if (main.navigating) scene.map.clearRoute()
            main.openApp("maps")
            var pp = scene.mapPoint(0.62, 0.42)
            scene.map.dropPin(pp.x, pp.y)
        }
        else if (st === "split") { if (main.navigating) scene.map.clearRoute(); main.openApp("media") }
        else if (st === "nomedia") { if (main.navigating) scene.map.clearRoute(); main.mediaSrc = noPlayer; main.openApp("media") }
        else if (st === "search") { main.openApp("maps"); main.openSearch() }
        else if (st === "search-typing" || st === "search-results") {
            main.openApp("maps"); main.openSearch()
            main.searchText = "kamp"; scene.map.search("kamp")
        }
        // stations nearby: chargers, or what the trip's button gives a petrol car
        else if (st === "stations" || st === "stations-petrol") { main.openApp("maps"); main.openStations(main.stationKind) }
        else if (st === "search-petrol") { main.openApp("maps"); main.openSearch() }
        else if (st === "nav-noplayer") { main.openApp("maps"); startRoute() }
        else if (st === "media-noplayer") main.openApp("media")
        else if (st === "nav-petrol" || st === "stop-petrol") { main.openApp("maps"); startRoute() }
        else if (st === "queue") { main.openApp("media"); main.showQueue = true }
        else if (st === "apps") main.openApp("apps")
        else if (st === "settings" || st === "settings-menubar" || st === "settings-traffic"
                 || st === "settings-player" || st === "settings-gps") main.openApp("settings")
        else if (st === "games") main.openApp("games")
        else if (st === "phone") main.openApp("phone")
        else if (st === "phone-contacts" || st === "phone-contacts-search" || st === "phone-keypad")
            main.openApp("phone")
        else if (st === "call-incoming") { main.openApp("phone"); phoneBook.ring("040 555 0123", "Aino Virtanen", true) }
        else if (st === "call-active" || st === "call-keypad") {
            main.openApp("phone")
            phoneBook.ring("040 555 0123", "Aino Virtanen", true)
            phoneBook.answer(); phoneBook.callDuration = 83; phoneBook.callChanged()
        }
        // a call while the map is on screen: the bar along the top
        else if (st === "call-banner" || st === "call-bar") {
            main.openApp("maps"); startRoute()
            phoneBook.ring("040 555 0123", "Aino Virtanen", true)
            if (st === "call-bar") { phoneBook.answer(); phoneBook.callDuration = 83; phoneBook.callChanged() }
        }
        else log("unknown state " + st)
    }
    // Once the state has settled: the details that depend on what loaded.
    function dress(st) {
        var pane = null
        if (st === "nav" || st === "nav-bare") {
            // lanes for the next turn, a faster route on offer, a posted limit
            var steps = scene.map._steps
            if (steps && steps.length)
                steps[scene.map._curStep].lanes = [ [ { shape: 4, hl: false } ], [ { shape: 1, hl: false } ],
                                                    [ { shape: 1, hl: true }, { shape: 5, hl: true } ] ]
            scene.map.nextLanes = steps && steps.length ? steps[scene.map._curStep].lanes : []
            scene.map.fasterRoute = { saveS: 240, inM: 800, until: Date.now() + 45000, route: null }
            scene.map.speedLimit = 50; scene.map.speedLimitInferred = false
        } else if (st === "stop-asking") {
            scene.map.fasterRoute = null
            scene.map.tripLabel = "Charging station, Mannerheimintie"
            scene.map.tripBusy = true
        } else if (st === "stop-failed") {
            // a stop on the way, with no routing server in reach
            scene.map.fasterRoute = null
            scene.cutRouter()
            scene.map.navigateVia(QtPositioning.coordinate(60.1850, 24.9200), "Charging station, Mannerheimintie")
        } else if (st === "stop-petrol") {
            scene.map.fasterRoute = null
            scene.map.navigateVia(QtPositioning.coordinate(60.1850, 24.9200), "Petrol station, Mannerheimintie", "fuel")
        } else if (st === "roundabout" || st === "roundabout-bare") {
            // the next maneuver as a roundabout, third exit, leaving to the left
            scene.map.fasterRoute = null
            scene.map.speedLimit = 50; scene.map.speedLimitInferred = false
            var rs = scene.map._steps
            if (rs && rs.length) {
                var cur = rs[scene.map._curStep]
                scene.savedStep = { at: scene.map._curStep, lanes: cur.lanes, rb: cur.rb || null, text: cur.text }
                cur.lanes = []
                cur.rb = { exit: 3, angle: -90, cw: false }
                cur.text = "At the roundabout, take the 3rd exit onto Nordenskiöldinkatu"
                scene.map.nextLanes = []
                scene.map.nextRoundabout = cur.rb
                scene.map.nextInstruction = cur.text
            }
            // and the parser itself, on a made-up OSRM answer: in from the
            // south (bearing 0), out to the east (bearing 90) = 90 to the right
            var parsed = scene.map._parseOsrm({ distance: 500, duration: 60,
                geometry: { coordinates: [[24.93, 60.17], [24.93, 60.171], [24.931, 60.1712], [24.933, 60.1712]] },
                legs: [ { steps: [
                    { name: "A", distance: 100, duration: 10, maneuver: { type: "depart", location: [24.93, 60.17], bearing_before: 0, bearing_after: 0 } },
                    { name: "B", distance: 60, duration: 10, driving_side: "right",
                      maneuver: { type: "roundabout", exit: 1, modifier: "right", location: [24.93, 60.171], bearing_before: 0, bearing_after: 45 } },
                    { name: "B", distance: 200, duration: 20, maneuver: { type: "exit roundabout", exit: 1, location: [24.931, 60.1712], bearing_before: 120, bearing_after: 90 } },
                    { name: "B", distance: 0, duration: 0, maneuver: { type: "arrive", location: [24.933, 60.1712], bearing_before: 90, bearing_after: 0 } } ] } ] })
            log("roundabout parse: " + JSON.stringify(parsed.steps.map(function(s) { return s.rb || null })))
        } else if (st === "speeding") {
            // 47 km/h where 40 is posted, 5 km/h tolerated: over
            scene.map.fasterRoute = null
            scene.map.speedLimit = 40; scene.map.speedLimitInferred = false
        } else if (st === "map" || st === "map-bare" || st === "split" || st === "nomedia"
                   || st === "traffic" || st === "traffic-slow") {
            // no posted limit known: the chip holds the speed alone
            scene.map.speedLimit = -1
        } else if (st === "drive" || st === "nav-plain" || st === "call-banner" || st === "call-bar") {
            scene.map.speedLimit = 50; scene.map.speedLimitInferred = false
            // (a small screen gave the map the whole screen when the route
            // started: now playing as the driver would open it then)
            if (st === "drive") main.openApp("media")
        } else if (st === "panned" || st === "panned-bare") {
            // the map dragged away from the car: the button to go back shows
            var a = scene.mapPoint(0.5, 0.5), b = scene.mapPoint(0.32, 0.66)
            scene.map.panBy(a.x, a.y, b.x, b.y)
        } else if (st === "overview") {
            scene.map.showOverview()
        }
        // Settings scrolled to the menu bar's edges, the traffic switch... (and
        // back to the top for the plain still)
        var sw = scene.find(main, st === "settings-traffic" ? "trafficSlowOnly"
                                  : st === "settings-player" ? "hidePlayer"
                                  : st === "settings-gps" ? "gps-auto" : "menubar-auto"), fl = sw ? sw.parent : null
        while (fl && !(fl.contentY !== undefined && fl.contentItem)) fl = fl.parent
        if (fl) fl.contentY = st !== "settings-menubar" && st !== "settings-traffic" && st !== "settings-player"
                              && st !== "settings-gps" ? 0
                              : Math.max(0, Math.min(fl.contentHeight - fl.height,
                                                     sw.mapToItem(fl.contentItem, 0, 0).y - sw.height))
        if (st === "search-results") {
            // the keyboard put away, as the Search key does
            var sp = scene.find(main, "SearchPane")
            if (sp) sp.kbHidden = true
        }
        pane = scene.find(main, "PhonePane")
        if (pane) {
            if (st === "phone") pane.tab = "recents"
            else if (st === "phone-contacts") { pane.tab = "contacts"; pane.contactKb = false; pane.setQuery("") }
            else if (st === "phone-contacts-search") { pane.tab = "contacts"; pane.contactKb = true; pane.setQuery("ko") }
            else if (st === "phone-keypad") { pane.tab = "keypad"; pane.dialBuffer = "0405550123" }
            else if (st === "call-keypad") pane.dtmfPad = true
        }
    }
    // From here on nothing answers a route request.
    property string router: ""
    function cutRouter() {
        scene.router = scene.map.routingUrl
        scene.map.routingUrl = "http://127.0.0.1:9"
    }
    // The route step the roundabout still borrowed, as the router gave it.
    property var savedStep: null
    function restoreStep() {
        var sv = scene.savedStep
        scene.savedStep = null
        if (!sv || !scene.map || !scene.map._steps || sv.at >= scene.map._steps.length) return
        var st = scene.map._steps[sv.at]
        st.lanes = sv.lanes; st.rb = sv.rb; st.text = sv.text
        scene.map.nextRoundabout = sv.rb
        scene.map.nextInstruction = sv.text
    }

    // An item on screen by its objectName (hidden panes are skipped: the
    // phone and the search pane each have a keyboard).
    function find(item, name) {
        if (!item || item.visible === false) return null
        if (item.objectName === name) return item
        var kids = item.children
        for (var i = 0; kids && i < kids.length; i++) {
            var hit = find(kids[i], name)
            if (hit) return hit
        }
        return null
    }
}
