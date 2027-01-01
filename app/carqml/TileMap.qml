import QtQuick 2.6
import QtPositioning 5.0

// A self-contained OSM "slippy map": plain QtQuick Image tiles laid out in a
// grid, centred on the live GPS position. Needs NO QtLocation geoservices
// plugin — on Sailfish (QtLocation 5.4.2) the osm plugin is absent, so the
// normal Map renders blank. QtPositioning (GPS) is available independently, so
// this works on-device. CarMain loads it when the real QtLocation map can't
// produce tiles.
Item {
    id: tm
    clip: true
    // What to say of a tile that failed: the server and the zoom. The rest of
    // the address is where the car is, and can hold an API key.
    function _tileName(url) {
        var host = String(url).match(/^[a-z]+:\/\/[^\/?]+/), z = String(url).match(/\/(\d{1,2})\/\d+\/\d+/)
        return (host ? host[0] : "?") + (z ? ", zoom " + z[1] : "")
    }
    function mlog(s) { if (typeof carScreen !== "undefined" && carScreen) carScreen.log("map: " + s); else console.log("map: " + s) }
    property bool _tileErrLogged: false
    property bool _tilesOkLogged: false
    property bool _trafficErrLogged: false
    property bool _fixLogged: false
    Component.onCompleted: {
        // Open where the car was last time (its tiles are in the disk cache)
        // at driving zoom, instead of a wide Helsinki view until the GPS fix.
        var last = (typeof carScreen !== "undefined" && carScreen && carScreen.lastFix) ? carScreen.lastFix : null
        if (last && (last.x !== 0 || last.y !== 0)) {
            centerLat = last.x; centerLon = last.y
            _rLat = last.x; _rLon = last.y
            zoom = drivingZoom
        }
        _applyGrid(_grid)
        mlog("TileMap loaded; tiles from " + (tileUrl.match(/^[a-z]+:\/\/[^\/?]+/) || ["?"])[0]
             + ", routing via " + (_ttRouting ? "TomTom (live traffic)"
                                               : (routeUrl("", "").match(/^[a-z]+:\/\/[^\/?]+/) || ["?"])[0])
             + " tiles=" + _tileCount
             + (last && (last.x !== 0 || last.y !== 0) ? " (from last position)" : ""))
    }
    // The provider or its key changed while the map was up: the next tile
    // result is about the new one.
    onTileUrlChanged: {
        if (_tileCount === 0) return
        _tileErrLogged = false; _tilesOkLogged = false
        mlog("tiles now from " + (tileUrl.match(/^[a-z]+:\/\/[^\/?]+/) || ["?"])[0])
    }
    property real _fixSavedAt: 0   // when lastFix was last stored (ms)

    // Centre of the view. Defaults to Helsinki until GPS gets a fix. This is the
    // DISPLAY centre: it animates smoothly between the 1 Hz GPS fixes so the map
    // pans fluidly instead of jumping once a second (the "laggy" feel).
    property real centerLat: 60.1699
    property real centerLon: 24.9384
    property bool _animatePan: false // off for the first fix (snap, don't fly from Helsinki)
    Behavior on centerLat { enabled: tm._animatePan && tm.follow; NumberAnimation { duration: 950; easing.type: Easing.Linear } }
    Behavior on centerLon { enabled: tm._animatePan && tm.follow; NumberAnimation { duration: 950; easing.type: Easing.Linear } }
    // Tile/render ANCHOR (snapped). Tiles are built against this and only rebuilt
    // when the car has moved ~a tile; between rebuilds the tile layer just
    // translates by the sub-anchor offset (_panX/_panY) — cheap and smooth.
    property real _rLat: 60.1699
    property real _rLon: 24.9384
    onZoomChanged: { _rLat = centerLat; _rLon = centerLon } // re-anchor tiles on zoom
    // Wide while we wait for a fix (so the "searching" area is visible), then
    // snap to a street-level driving zoom once we actually know where we are.
    property int zoom: 15
    property int drivingZoom: 17
    // While navigating: close in town, further out as speed rises (like
    // Google Maps), unless the driver zoomed by hand in the last 30 s.
    property int navZoom: 18
    property double _manualZoomUntil: 0
    property int _zoomVotes: 0
    function zoomBy(d) {
        zoom = Math.max(4, Math.min(19, zoom + d))
        _manualZoomUntil = Date.now() + 30000
        _touchedAt = Date.now()
        previewAuto = false
    }
    // Zooms out with speed: one level from 60 km/h, two from 100. Zooming
    // back in waits until the speed is 12 km/h under the threshold, and no
    // step follows another within 15 s, so a speed that hovers around a
    // threshold doesn't keep redrawing the map.
    property double _autoZoomAt: 0
    function _autoZoom() {
        if (!navigating || !follow || Date.now() < _manualZoomUntil) { _zoomVotes = 0; _aheadZoom = -1; return }
        var step = Math.max(0, Math.min(2, navZoom - zoom))
        if (speedKmh >= 100) step = 2
        else if (speedKmh >= 60) step = (step === 2 && speedKmh >= 88) ? 2 : 1
        else step = (step >= 1 && speedKmh >= 48) ? 1 : 0
        var want = navZoom - step
        if (want === zoom) { _zoomVotes = 0; _aheadZoom = -1; return }
        _aheadZoom = want       // loaded ahead while the step waits
        if (++_zoomVotes < 3 || Date.now() - _autoZoomAt < 15000) return   // 3 fixes in a row
        _autoZoomAt = Date.now()
        zoom = want
        _aheadZoom = -1
        _zoomVotes = 0
    }
    readonly property int tileSize: 256
    property bool night: (typeof carScreen !== "undefined" && carScreen) ? carScreen.nightMode : false
    // The route line and the car marker: CarMain passes the ambience's highlight
    // colour (and its own blue when that would read as a traffic colour).
    property color routeColor: "#1fb4e0"
    property color routeCasingColor: night ? "#0b3b4a" : "white"
    property color markerColor: routeColor
    property color markerEdgeColor: "white"
    property string fontFamily: ""
    // Radius of the rounded corners the embedding pane cuts off the map, so
    // what sits in a corner (the attribution) can keep clear of the cut.
    property real cornerRadius: 0
    // Tile URL template ({z}/{x}/{y}, optional {s}) from the phone settings;
    // osmTileHost (a "https://host/" prefix) overrides it for offline testing.
    property string tileUrl: (typeof osmTileHost !== "undefined" && osmTileHost)
                             ? osmTileHost + "{z}/{x}/{y}.png"
                             : (typeof carScreen !== "undefined" && carScreen && carScreen.tileUrl)
                               ? carScreen.tileUrl : "https://tile.openstreetmap.org/{z}/{x}/{y}.png"
    // OSRM-compatible routing server: "https://host[/prefix][/route/v1/<profile>][?key=...]",
    // or "tomtom": TomTom's routing with the traffic key (see _fetchTomTom).
    property string routingUrl: (typeof carScreen !== "undefined" && carScreen && carScreen.routingUrl)
                                ? carScreen.routingUrl : "https://router.project-osrm.org"
    readonly property bool _ttRouting: routingUrl === "tomtom" && trafficKey !== ""
    // The provider's own night style, when it has one: at night the map
    // then shows those tiles instead of dimming the day ones.
    property string tileNightUrl: (typeof carScreen !== "undefined" && carScreen && carScreen.tileNightUrl)
                                  ? carScreen.tileNightUrl : ""
    readonly property bool _nightTiles: night && tileNightUrl !== ""
    // Double-resolution (512-pixel) tiles, where the provider has them and
    // they are switched on. The map then draws the level one step coarser in
    // cells twice the size: the same area as before, with text and roads
    // twice as large, and every screen pixel still a tile pixel.
    property string tileHiUrl: (typeof carScreen !== "undefined" && carScreen && carScreen.tileHiUrl)
                               ? carScreen.tileHiUrl : ""
    property string tileHiNightUrl: (typeof carScreen !== "undefined" && carScreen && carScreen.tileHiNightUrl)
                                    ? carScreen.tileHiNightUrl : ""
    readonly property string _tileTemplate: _nightTiles ? (tileHiNightUrl || tileNightUrl) : (tileHiUrl || tileUrl)
    readonly property bool _hiRes: (_nightTiles ? tileHiNightUrl : tileHiUrl) !== ""
    // The tile level drawn at zoom z.
    function levelFor(z) { return Math.max(0, Math.min(z - (_hiRes ? 1 : 0), tileMaxZoom)) }
    function tileSrc(z, x, y) {
        return _tileTemplate.split("{z}").join(z).split("{x}").join(x).split("{y}").join(y)
                      .split("{s}").join("abc".charAt((x + y) % 3))
    }
    // The finest zoom level the provider serves; zoomed in further, that
    // level is drawn enlarged.
    property int tileMaxZoom: (typeof carScreen !== "undefined" && carScreen && carScreen.tileMaxZoom)
                              ? carScreen.tileMaxZoom : 19
    property string attribution: (typeof carScreen !== "undefined" && carScreen && carScreen.tileAttribution)
                                 ? carScreen.tileAttribution : "© OpenStreetMap contributors"
    // Areas downloaded on the phone (TileStore): a stored tile is loaded from
    // its file instead of the network, and where a tile is missing a coarser
    // stored one is drawn underneath, so the map is never blank offline.
    property var store: (typeof tileStore !== "undefined" && tileStore) ? tileStore : null
    // How many seconds of driving the map may load ahead of the car, along
    // the route or straight on (see _aheadWanted). 0 for the providers whose
    // terms rule out fetching more than the view and a margin, which is most
    // public ones.
    property int lookAhead: (typeof carScreen !== "undefined" && carScreen && carScreen.tileLookAhead)
                            ? carScreen.tileLookAhead : 0
    readonly property int _storeRev: store ? store.revision : 0
    // A route request URL: the server's own query (an API key) is kept and our
    // parameters are added; a pasted ".../route/v1/<profile>" keeps its profile.
    function routeUrl(coords, params) {
        var base = routingUrl === "tomtom" ? "https://router.project-osrm.org" : routingUrl
        var query = "", profile = "driving"
        var q = base.indexOf("?")
        if (q >= 0) { query = base.substring(q + 1); base = base.substring(0, q) }
        base = base.replace(/\/+$/, "")
        var m = base.match(/\/route\/v1\/([^\/]+)$/)
        if (m) { profile = m[1]; base = base.substring(0, base.length - m[0].length) }
        return base + "/route/v1/" + profile + "/" + coords + "?" + params + (query ? "&" + query : "")
    }
    property bool follow: true   // keep the view centred on GPS

    // --- the map moved by hand ---
    // A finger drags the map away from the car (panBy), or a route is laid
    // out whole (showOverview, the route preview): the view then stays where
    // it was put, the car's marker moves across it, and recenter() goes back
    // to following. The map keeps the rotation it had when it was let go of
    // the car, so it doesn't turn under the finger with every bend.
    readonly property bool panned: !follow
    property real _freeRot: 0           // the map's rotation while it isn't following
    property bool _flatView: false      // a whole route in view: north-up and flat, whatever the map's mode
    property int _zoomBack: -1          // the zoom to return to on recenter()
    // Where the car is drawn while the view is elsewhere: glides between the
    // GPS fixes like the view's centre does while following.
    property double _carLat: 0
    property double _carLon: 0
    Behavior on _carLat { enabled: tm._animatePan; NumberAnimation { duration: 950; easing.type: Easing.Linear } }
    Behavior on _carLon { enabled: tm._animatePan; NumberAnimation { duration: 950; easing.type: Easing.Linear } }
    // The part of the map no card covers, in this item's pixels (from
    // CarMain): a whole route is fitted into it.
    property rect viewArea: Qt.rect(0, 0, width, height)

    function _beginFree() {
        if (!follow) return
        _freeRot = headingUp ? -_dispHeading : 0
        _zoomBack = zoom
        follow = false
        _lead.x = 0; _lead.y = 0
    }
    // Tile coordinates back to degrees.
    function tx2lon(tx, z) { return tx / Math.pow(2, z) * 360.0 - 180.0 }
    function ty2lat(ty, z) {
        var n = Math.PI * (1 - 2 * ty / Math.pow(2, z))
        return Math.atan((Math.exp(n) - Math.exp(-n)) / 2) * 180.0 / Math.PI
    }
    // Puts the view's centre at a world pixel of the current zoom.
    function _centerOnWorld(wx, wy) {
        var lat = Math.max(-84, Math.min(84, ty2lat(wy / tileSize, zoom)))
        var lon = tx2lon(wx / tileSize, zoom)
        centerLat = lat; centerLon = lon
        var dx = (lon2tx(lon, zoom) - lon2tx(_rLon, zoom)) * tileSize
        var dy = (lat2ty(lat, zoom) - lat2ty(_rLat, zoom)) * tileSize
        if (Math.abs(dx) > tileSize || Math.abs(dy) > tileSize) { _rLat = lat; _rLon = lon }
    }
    // A finger moved from (x0, y0) to (x1, y1), in this item's pixels: the
    // map goes with it. Measured on the map itself, so the place under the
    // finger stays under it whatever the rotation and the tilt.
    function panBy(x0, y0, x1, y1) {
        var a = tileLayer.mapFromItem(tm, x0, y0), b = tileLayer.mapFromItem(tm, x1, y1)
        var dx = b.x - a.x, dy = b.y - a.y
        // Near the horizon of the tilted map a finger's width is kilometres.
        var most = Math.max(width, height)
        if (!(Math.abs(dx) <= most && Math.abs(dy) <= most)) return
        _beginFree()
        previewAuto = false
        _centerOnWorld(lon2tx(centerLon, zoom) * tileSize - dx, lat2ty(centerLat, zoom) * tileSize - dy)
    }
    // The place shown at a point of this item.
    function coordAt(x, y) {
        var p = tileLayer.mapFromItem(tm, x, y)
        return QtPositioning.coordinate(Math.max(-84, Math.min(84, ty2lat((p.y + _originY) / tileSize, zoom))),
                                        tx2lon((p.x + _originX) / tileSize, zoom))
    }
    // Back to the car, the way the map was before it was moved.
    function recenter() {
        var back = _zoomBack
        _zoomBack = -1
        _flatView = false
        if (_fix.latitudeValid && _fix.longitudeValid) {
            centerLat = _carLat; centerLon = _carLon
            _rLat = _carLat; _rLon = _carLon
        }
        follow = true
        if (navigating && Date.now() >= _manualZoomUntil) zoom = navZoom
        else if (back >= 0) zoom = back
    }
    // Lays a stretch of [[lon, lat], ...] lines out whole, north-up, in the
    // part of the map no card covers.
    function _fitLines(lines) {
        var w = 180, e = -180, s = 90, n = -90, i, j
        for (i = 0; i < lines.length; i++)
            for (j = 0; j < lines[i].length; j++) {
                var p = lines[i][j]
                if (p[0] < w) w = p[0]
                if (p[0] > e) e = p[0]
                if (p[1] < s) s = p[1]
                if (p[1] > n) n = p[1]
            }
        if (w > e || s > n) return
        _beginFree()
        _freeRot = 0
        _flatView = true
        var va = viewArea, aw = Math.max(64, va.width * 0.8), ah = Math.max(64, va.height * 0.8)
        var z = 18
        for (; z > 4; z--) {
            var bw = (lon2tx(e, z) - lon2tx(w, z)) * tileSize, bh = (lat2ty(s, z) - lat2ty(n, z)) * tileSize
            if (bw <= aw && bh <= ah) break
        }
        zoom = z
        // The middle of the lines goes to the middle of that part; the view's
        // centre is drawn focusX/focusY from the middle of the item.
        var mx = (lon2tx(w, z) + lon2tx(e, z)) / 2 * tileSize, my = (lat2ty(n, z) + lat2ty(s, z)) / 2 * tileSize
        var ox = (va.x + va.width / 2) - (width / 2 + focusX), oy = (va.y + va.height / 2) - (height / 2 + focusY)
        _centerOnWorld(mx - ox, my - oy)
        _rLat = centerLat; _rLon = centerLon
    }
    // The rest of the route being driven, whole.
    function showOverview() {
        if (!navigating || _routeCoords.length < 2) return
        var here = hereCoord()
        _fitLines([_routeCoords.slice(Math.max(0, _routeAt)), [[here.longitude, here.latitude]]])
    }

    // Orientation: false = north-up (fixed), true = heading-up (the map rotates
    // with the car so "up" is the direction of travel, like Google Maps). The
    // compass button in CarMain toggles carScreen.mapHeadingUp (persisted by the
    // Controller, so the choice survives restarts); _dispHeading is the heading used.
    property bool headingUp: (typeof carScreen !== "undefined" && carScreen) ? carScreen.mapHeadingUp : false
    property real _dispHeading: 0
    // The rotation of the map on screen.
    readonly property real _rot: follow ? (headingUp ? -_dispHeading : 0) : _freeRot
    // 3D: the heading-up map laid back, seen from behind and above the car,
    // so the road ahead runs up the screen into the distance. The same flat
    // tiles under a perspective; the compass button in CarMain cycles north-up,
    // heading-up, 3D (carScreen.mapTilt, persisted like the orientation).
    property bool tilt: (typeof carScreen !== "undefined" && carScreen && carScreen.mapTilt) ? true : false
    readonly property bool _tilted: tilt && headingUp && !_flatView
    // The eye of a QtQuick rotation is 1024 pixels in front of the screen.
    // The angle puts the horizon at 1.9 times the car's height on screen:
    // well above the top edge, so the map ends in haze, not in a line.
    readonly property real _eye: 1024
    readonly property real _carTop: Math.max(1, height / 2 + focusY)       // pixels from the car to the top edge
    readonly property real _tiltMax: Math.max(28, Math.min(52, Math.atan(_eye / (1.9 * _carTop)) * 180 / Math.PI))
    property real _tiltDeg: _tilted ? _tiltMax : 0
    Behavior on _tiltDeg { NumberAnimation { duration: 350; easing.type: Easing.InOutQuad } }
    // How far from the car (pixels on the flat map) the tilted view shows
    // ground: to the top corners of the screen. 0 when flat.
    readonly property real _reach: {
        if (!_tilted || width <= 0) return 0
        var a = _tiltMax * Math.PI / 180, y = _carTop
        var ahead = y * _eye / (_eye * Math.cos(a) - y * Math.sin(a))
        var side = (width / 2 + Math.abs(focusX)) * (_eye + ahead * Math.sin(a)) / _eye
        return Math.ceil(Math.sqrt(ahead * ahead + side * side))
    }
    // Current speed in km/h from the GPS fix (-1 until known / when invalid), so
    // CarMain can show a Google-Maps-style speedometer in the corner.
    property int speedKmh: -1
    // Posted speed limit of the road we're on (km/h), -1 when unknown. From the
    // OSM maxspeed tag of the nearest road via Nominatim reverse geocoding,
    // throttled (one lookup per >= 8 s and >= 120 m moved; usage policy allows
    // 1/s). While navigating we look up the route point nearest to us, so a side
    // street next to the road doesn't win.
    property int speedLimit: -1
    // True when speedLimit is the country's default for this kind of road
    // (e.g. an untagged residential street in Germany -> 50), not a tagged
    // or signed limit. Shown differently and never flags speeding.
    property bool speedLimitInferred: false
    property var _limitAt: null
    property double _limitTime: 0
    property bool _limitBusy: false
    property var _limitXhr: null
    property int _limitMisses: 0
    function _checkSpeedLimit(here) {
        var now = Date.now()
        // Qt 5.6 network requests have no timeout: one stalled by a network
        // switch (home WiFi -> car WiFi) would block every later lookup.
        if (_limitBusy && now - _limitTime > 15000) {
            if (_limitXhr) _limitXhr.abort()
            _limitBusy = false
        }
        if (_limitBusy) return
        if (_limitAt && (now - _limitTime < 8000 || here.distanceTo(_limitAt) < 120)) return
        var q = here
        if (navigating && _routeCoords.length) {
            var best = -1, c = _routeCoords
            for (var i = 0; i < c.length; i++) {
                var v = QtPositioning.coordinate(c[i][1], c[i][0]), d = here.distanceTo(v)
                if (best < 0 || d < best) { best = d; q = v }
            }
            if (best > offRouteM) q = here   // off the route: use where we are
        }
        // A copy: `here` may be the GPS position's coordinate, a live reference that
        // follows the GPS. Stored as is, the distance since the last lookup
        // stayed 0 and the limit never updated after the first one.
        _limitBusy = true; _limitAt = _copyCoord(here); _limitTime = now
        q = _copyCoord(q)
        var xhr = new XMLHttpRequest()
        _limitXhr = xhr
        xhr.onreadystatechange = function() {
            if (xhr.readyState !== XMLHttpRequest.DONE || xhr !== _limitXhr) return
            _limitBusy = false; _limitXhr = null
            if (xhr.status !== 200) {
                mlog("speed limit lookup failed: HTTP " + xhr.status)
                return
            }
            try {
                var r = JSON.parse(xhr.responseText)
                // Ignore paths the car can't be on (keep the last limit).
                if (r.category !== "highway" || /^(footway|cycleway|path|pedestrian|steps|track|bridleway|corridor)$/.test(r.type))
                    return
                var res = _limitFor(r.type, r.extratags || {}, (r.address || {}).country_code)
                var before = speedLimit
                if (res.kmh > 0) { _limitMisses = 0; speedLimit = res.kmh; speedLimitInferred = res.inferred }
                else if (++_limitMisses >= 2) speedLimit = -1  // road has no tag: don't show a stale limit
                if (speedLimit !== before)
                    mlog("speed limit " + (speedLimit > 0 ? speedLimit + " km/h" + (speedLimitInferred ? " (default)" : "")
                                                         : "unknown") + " on a " + r.type + " road")
            } catch (e) { }
        }
        xhr.open("GET", "https://nominatim.openstreetmap.org/reverse?format=jsonv2&zoom=17&extratags=1&layer=address"
                 + "&lat=" + q.latitude.toFixed(6) + "&lon=" + q.longitude.toFixed(6))
        xhr.send()
    }
    // Legal defaults (km/h) for implicit OSM limits ("AT:urban") and for roads
    // with no limit tagged at all. -1 = no general limit (German Autobahn).
    readonly property var _limitDefaults: ({
        sk: { urban: 50, rural: 90, motorway: 130, trunk: 130, living_street: 20 },
        cz: { urban: 50, rural: 90, motorway: 130, living_street: 20 },
        pl: { urban: 50, rural: 90, motorway: 140, expressway: 120, living_street: 20 },
        hu: { urban: 50, rural: 90, motorway: 130, trunk: 110, living_street: 20 },
        at: { urban: 50, rural: 100, motorway: 130 },
        de: { urban: 50, rural: 100, motorway: -1 },
        fi: { urban: 50, rural: 80, motorway: 120, living_street: 20 },
        fr: { urban: 50, rural: 80, motorway: 130 },
        it: { urban: 50, rural: 90, motorway: 130 },
        gb: { urban: 48, rural: 97, nsl_single: 97, nsl_dual: 113, motorway: 113 }
    })
    // {kmh, inferred} for a reverse-geocoded road: a numeric maxspeed wins;
    // then an implicit zone ("AT:urban", "DE:zone30") in maxspeed /
    // maxspeed:type / source:maxspeed / zone:maxspeed; then, untagged, the
    // country's default for the road type (residential, lit or built-up
    // through roads -> urban; motorway; living street), marked inferred.
    function _limitFor(type, t, cc) {
        var n = _parseMaxspeed(t.maxspeed)
        if (n > 0) return { kmh: n, inferred: false }
        if (t.maxspeed === "none") return { kmh: -1, inferred: false }
        var keys = ["maxspeed", "maxspeed:type", "source:maxspeed", "zone:maxspeed"]
        for (var i = 0; i < keys.length; i++) {
            n = _zoneLimit(t[keys[i]])
            if (n > 0) return { kmh: n, inferred: false }
        }
        var d = _limitDefaults[(cc || "").toLowerCase()]
        if (!d) return { kmh: -1, inferred: false }
        var kind = ""
        if (type === "motorway") kind = "motorway"
        else if (type === "living_street") kind = "living_street"
        else if (type === "residential") kind = "urban"
        else if (/^(primary|secondary|tertiary|unclassified)$/.test(type)
                 && (t.lit === "yes" || (t.sidewalk && t.sidewalk !== "no") || t.abutters))
            kind = "urban"
        n = kind && d[kind] !== undefined ? d[kind] : -1
        return { kmh: n, inferred: n > 0 }
    }
    // "AT:urban" -> that country's urban default; "DE:zone30"/"zone:30" -> 30.
    function _zoneLimit(v) {
        if (!v) return -1
        v = String(v)
        var z = /zone:?([0-9]+)/i.exec(v)
        if (z) return parseInt(z[1])
        var m = /^([A-Za-z]{2}):([a-z_]+)$/.exec(v.trim())
        if (!m) return -1
        var d = _limitDefaults[m[1].toLowerCase()]
        var k = m[2] === "living_street" ? "living_street" : m[2]
        return (d && d[k] !== undefined) ? d[k] : -1
    }
    // OSM maxspeed: "50", "50 mph", "50;30" (take the first). Implicit zone
    // values ("FI:urban") and "none"/"signals" give -1 here (see _zoneLimit).
    function _parseMaxspeed(v) {
        if (!v) return -1
        var m = /^\s*([0-9]+)\s*(mph|knots)?/i.exec(String(v).split(";")[0])
        if (!m) return -1
        var n = parseInt(m[1])
        if (m[2] && m[2].toLowerCase() === "mph") n = Math.round(n * 1.609344)
        return (n > 0 && n < 200) ? n : -1
    }
    // Tiles/route/markers live on a SQUARE canvas sized to the viewport diagonal
    // so that, when rotated, its corners still cover the whole visible area.
    // The car sits focusX/focusY pixels from the viewport centre (CarMain keeps
    // it in the middle of the part of the map its cards leave uncovered); the
    // canvas grows by twice that so it still covers the viewport.
    property real focusX: 0
    property real focusY: 0
    readonly property real _canvas: Math.ceil(Math.sqrt(width * width + height * height)
                                              + 2 * Math.max(Math.abs(focusX), Math.abs(focusY)))
    // Marker / route sizes follow the short edge (the map may be very wide).
    readonly property real _u: Math.min(width, height)

    // --- live traffic overlay (TomTom flow tiles) ---
    // Keyless OSM has no traffic data, so this needs a user-supplied TomTom key
    // (phone settings). When present and enabled, coloured traffic-flow tiles are
    // laid over the base map for exactly the area on screen (which follows the car).
    property string trafficKey: (typeof carScreen !== "undefined" && carScreen) ? carScreen.trafficKey : ""
    property bool trafficOn: (typeof carScreen !== "undefined" && carScreen) ? carScreen.trafficEnabled : false
    // Only the slow roads (car Settings). TomTom has no such style: even
    // "relative-delay" keeps the nearly free and the yellow ones, which in a
    // town is most of them. So take "reduced-sensitivity", where a road must be
    // slow for its class to change colour, and drop what is not orange or red
    // (see the traffic tiles' shader).
    property bool trafficSlowOnly: (typeof carScreen !== "undefined" && carScreen) ? carScreen.trafficSlowOnly === true : false
    // Stills only: a folder of saved traffic tiles to draw instead of asking
    // TomTom (flow-<style>-<z>-<x>-<y>.png, see tools/shots/carshots.sh).
    property string trafficTiles: ""
    // big: the tile is drawn in a double-size cell, so ask for 512 pixels.
    function trafficUrl(z, x, y, big) {
        if (trafficTiles !== "")
            return trafficTiles + "/flow-" + (trafficSlowOnly ? "reduced-sensitivity" : "relative")
                 + "-" + z + "-" + x + "-" + y + ".png"
        return "https://api.tomtom.com/traffic/map/4/tile/flow/"
             + (trafficSlowOnly ? "reduced-sensitivity/" : "relative/")
             + z + "/" + x + "/" + y + ".png?key=" + trafficKey + (big ? "&tileSize=512" : "")
    }

    // --- navigation API (consumed by CarMain via navMap) ---
    readonly property bool usable: true
    property bool searching: false
    property var geocodeModel: []            // [{address:{text}, coordinate}]
    property bool navigating: false
    property string destinationLabel: ""
    property string summary: ""              // "12 km · 18 min"
    property string nextInstruction: ""      // e.g. "Turn right onto Main St"
    property string nextDistance: ""         // e.g. "300 m"
    property int maneuverDir: 0              // QtLocation RouteManeuver.Direction-style
    // The next maneuver when it is a roundabout, else null: {exit: which exit
    // to take (0 = unknown), angle: where it leaves, in degrees against the
    // way in (0 straight on, 90 to the right, -90 to the left, 180 back),
    // cw: traffic goes round clockwise (left-hand traffic)}.
    property var nextRoundabout: null
    // Lanes at the next maneuver (from OSRM): [[{shape, hl}, ...], ...], one
    // entry per lane, left to right; hl = this arrow is on the route. shape:
    // 0 none, 1 straight, 2/3 slight left/right, 4/5 left/right, 6/7 sharp
    // left/right, 8/9 u-turn (left/right-hand traffic). Empty when unknown.
    property var nextLanes: []
    // What the turn card names when the instruction's own road isn't it:
    // "Exit 8 · Airport" for a motorway exit. Empty otherwise.
    property string nextRoad: ""
    // Seconds of traffic delay on the rest of the route (TomTom routing).
    property int trafficDelayS: 0
    // A faster route on offer: {saveS, inM (where it leaves ours), until,
    // route}, or null. takeFasterRoute() switches to it; it goes away by
    // itself before its turn-off, and isn't offered again for a while.
    property var fasterRoute: null
    property int remainingM: 0
    property int remainingS: 0
    property string etaText: ""
    // Auto-end navigation once we're on the final leg and within this many metres
    // of the destination, so the user doesn't have to stop it by hand.
    property int arrivalM: 35

    // Estimated battery charge on arrival (%), for an electric car, computed from
    // the car's reported state-of-charge and remaining range vs. the route's
    // remaining distance (the car's range already embeds its consumption model):
    //   arrival% = SoC% * (range - distanceToGo) / range
    // -1 when not an EV / no car energy data / not navigating. Reactive on the
    // carScreen energy properties and the live remaining distance.
    readonly property int evArrivalPct: {
        if (typeof carScreen === "undefined" || !carScreen || !carScreen.evElectric)
            return -1
        if (!navigating || carScreen.evRange <= 0 || carScreen.evLevel < 0)
            return -1
        var remKm = remainingM / 1000.0
        var pct = Math.round(carScreen.evLevel * (carScreen.evRange - remKm) / carScreen.evRange)
        return Math.max(0, Math.min(100, pct))
    }
    // route internals
    property var _routeCoords: []            // [[lon,lat], ...] drawn polyline
    property var _steps: []                   // [{text,dir,lat,lon,dist}]
    property int _curStep: 0
    property var _destCoord: null
    property int _totalM: 0                    // whole-route distance/time, for live
    property int _totalS: 0                    // remaining estimates as we progress
    property int _offCount: 0                  // consecutive off-route GPS samples
    property double _lastReroute: 0            // ms timestamp of the last reroute
    property bool _rerouting: false            // a reroute request is in flight
    property int _routeGen: 0                  // counts route requests: a late answer is dropped
    property int _routeRev: 0                  // counts routes applied (repaints the line)
    property bool _routeTT: false              // the route in use came from TomTom
    property var _jams: []                     // slow stretches: [{a, b: route points, mag 0-4, delay s}]
    property int _delayTotal: 0                // the whole route's traffic delay (s)
    property var _routeCum: []                 // metres along the route at each of its points
    property double _progM: 0                  // how far along the route the car is, in metres
    property double _progAt: 0                 // when it was last seen there (ms)
    property bool _progKnown: false            // it has been seen on this route
    property bool _onRoute: false              // the last fix was on it
    property var _progJump: null               // seen further on than it can be: {n, from, m, at}
    readonly property int offRouteM: 45        // metres off the line that counts as off-route

    // --- geocoding (Nominatim) + routing (OSRM) over plain HTTP. QtLocation's
    // osm plugin fails to load on-device, so we talk to the public OSM services
    // directly; the engine's NAM factory stamps the required User-Agent. ---
    // Two passes: first a tight box (~30 km) around us with bounded=1, then
    // the wide query (~200 km viewbox as a preference only). Nominatim ranks
    // by global importance before applying the viewbox, so a wide query for
    // a shop's name returns ten foreign namesakes and never the local
    // mall; the bounded local pass finds it. Order: a town/city named exactly
    // what was typed ("Augsburg"), then local hits in ~3 km distance bands
    // (Nominatim's relevance within a band, so the mall beats the shops
    // inside it), then the wide ones nearest-first.
    property int _geoGen: 0
    property var _geoLocal: []
    property double _geoLast: 0               // ms of the last Nominatim search
    property var _geoPending: null            // request waiting for the 1/s gap
    Timer {   // Nominatim usage policy: at most one request per second
        id: geoGap
        onTriggered: { var r = _geoPending; _geoPending = null; if (r) _geoSend(r.url, r.cb) }
    }
    function _geoSend(url, cb) {
        var wait = _geoLast + 1100 - Date.now()
        if (wait > 0) {   // a newer request simply replaces a waiting one
            _geoPending = { url: url, cb: cb }; geoGap.interval = wait; geoGap.restart(); return
        }
        _geoLast = Date.now()
        var xhr = new XMLHttpRequest()
        xhr.onreadystatechange = function() {
            if (xhr.readyState !== XMLHttpRequest.DONE) return
            if (xhr.status !== 200) { mlog("geocode http " + xhr.status); cb(null); return }
            try { cb(JSON.parse(xhr.responseText)) }
            catch (e) { mlog("geocode parse err " + e); cb(null) }
        }
        xhr.open("GET", url); xhr.send()
    }
    function _geoBox(here, d) {
        return (here.longitude - d) + "," + (here.latitude + d) + ","
             + (here.longitude + d) + "," + (here.latitude - d)
    }
    // A short title + "street number, town" line for a Nominatim hit instead
    // of its full display_name ("Marienplatz, 8, Marienplatz, Altstadt,
    // München, Bayern, 80331, Deutschland, ..."). label = "title, sub" is
    // what goes to the trip card, the cluster and recent destinations.
    function _geoNames(r, dist) {
        var a = r.address || {}
        var street = a.road || a.pedestrian || a.square || a.footway || ""
        var hn = a.house_number || ""
        if (street && hn) street += " " + hn
        var town = a.city || a.town || a.village || a.municipality || a.hamlet || ""
        var title = r.name || street || hn || (r.display_name || "").split(",")[0]
        var parts = []
        if (street && street !== title) parts.push(street)
        if (town && town !== title) parts.push(town)
        if (!parts.length) {   // a town/region itself: say where it is
            var reg = a.state || a.county || ""
            if (reg && reg !== title) parts.push(reg)
        }
        if (a.country && (dist > 60000 || !parts.length)) parts.push(a.country)
        var sub = parts.join(", ")
        return { title: title, sub: sub, label: sub ? title + ", " + sub : title }
    }
    function _geoRows(arr, here) {
        var out = []
        for (var i = 0; arr && i < arr.length; i++) {
            var c = QtPositioning.coordinate(parseFloat(arr[i].lat), parseFloat(arr[i].lon))
            var nm = _geoNames(arr[i], here.distanceTo(c))
            out.push({ address: { text: nm.label }, title: nm.title, sub: nm.sub, coordinate: c,
                       _dist: here.distanceTo(c), _imp: arr[i].importance || 0,
                       _key: arr[i].osm_type + arr[i].osm_id, _rank: i,
                       _name: (arr[i].name || "").toLowerCase(), _prank: arr[i].place_rank || 30 })
        }
        return out
    }
    function search(text) {
        var gen = ++_geoGen
        if (!text || text.length < 2) { geocodeModel = []; searching = false; _geoPending = null; return }
        searching = true
        var here = (_fix.latitudeValid && _fix.longitudeValid)
                   ? _fix.coordinate : QtPositioning.coordinate(centerLat, centerLon)
        var q = "&q=" + encodeURIComponent(text)
        var base = "https://nominatim.openstreetmap.org/search?format=jsonv2&limit=10&addressdetails=1"
        _geoSend(base + "&bounded=1&viewbox=" + _geoBox(here, 0.3) + q, function(arr) {
            if (gen !== _geoGen) return
            _geoLocal = _geoRows(arr, here).sort(function(a, b) {
                return (Math.floor(a._dist / 3000) - Math.floor(b._dist / 3000)) || (a._rank - b._rank)
            })
            geocodeModel = _geoLocal          // show local hits right away
            _geoSend(base + "&viewbox=" + _geoBox(here, 2.0) + q, function(arr2) {
                if (gen !== _geoGen) return
                searching = false
                var seen = {}, out = _geoLocal.slice()
                for (var i = 0; i < out.length; i++) seen[out[i]._key] = true
                var wide = _geoRows(arr2, here).filter(function(r) {
                    if (seen[r._key]) return false
                    seen[r._key] = true; return true
                })
                wide.sort(function(a, b) { return (a._dist - b._dist) || (b._imp - a._imp) })
                var want = text.trim().toLowerCase(), top = []
                out = out.concat(wide).filter(function(r) {
                    if (r._prank <= 16 && r._name === want) { top.push(r); return false }
                    return true
                })
                geocodeModel = top.concat(out)
                var near = geocodeModel.length ? Math.round(geocodeModel[0]._dist / 1000) : -1
                mlog("geocode: " + _geoLocal.length + " local + "
                     + wide.length + " wide" + (near >= 0 ? " (first " + near + " km)" : ""))
            })
        })
    }

    // --- charging or petrol stations nearby (OpenStreetMap via Nominatim; no key) ---
    // [{address:{text}, sub, coordinate, _dist, kw}], nearest first. Nominatim
    // returns at most 40 hits per box in no distance order, so look ~5 km around
    // first and widen to stationRadiusKm only when that finds few. (Overpass
    // would be the natural API, but its public servers routinely take 40 s+.)
    property var stationModel: []
    property bool stationSearching: false
    readonly property int stationRadiusKm: 25
    property string _stationKind: "charging"   // or "fuel"
    property int _stationGen: 0                // an answer to an older search is dropped
    property var _stationHere: null
    property var _stationSeen: ({})
    function findStations(kind) {
        ++_stationGen
        stationWiden.stop()
        _stationKind = kind
        _stationHere = hereCoord()
        stationModel = []
        _stationSeen = {}
        stationSearching = true
        _stationQuery(5)
    }
    Timer {   // Nominatim usage policy: at most one request per second
        id: stationWiden; interval: 1100
        onTriggered: _stationQuery(stationRadiusKm)
    }
    function _stationQuery(km) {
        var here = _stationHere, gen = _stationGen, fuel = _stationKind === "fuel"
        var amenity = fuel ? "fuel" : "charging_station"
        var dLat = km / 111.0, dLon = km / (111.0 * Math.max(0.2, Math.cos(here.latitude * Math.PI / 180)))
        var vb = (here.longitude - dLon).toFixed(4) + "," + (here.latitude + dLat).toFixed(4) + ","
               + (here.longitude + dLon).toFixed(4) + "," + (here.latitude - dLat).toFixed(4)
        var url = "https://nominatim.openstreetmap.org/search?format=jsonv2&limit=40&bounded=1"
                + "&extratags=1&amenity=" + amenity + "&viewbox=" + vb
        var xhr = new XMLHttpRequest()
        xhr.onreadystatechange = function() {
            if (xhr.readyState !== XMLHttpRequest.DONE || gen !== _stationGen) return
            var out = stationModel.slice(0)
            if (xhr.status === 200) {
                try {
                    var arr = JSON.parse(xhr.responseText)
                    for (var i = 0; i < arr.length; i++) {
                        var r = arr[i], key = r.osm_type + r.osm_id
                        if (_stationSeen[key]) continue
                        _stationSeen[key] = true
                        var t = r.extratags || {}
                        // The word finds names as well (a bar called "Fuel"),
                        // and companies have pumps of their own.
                        if (fuel && (r.type !== "fuel" || t.access === "private" || t.access === "no")) continue
                        var c = QtPositioning.coordinate(parseFloat(r.lat), parseFloat(r.lon))
                        var title = r.name || (fuel && t.brand) || t.operator || t.network || t.brand
                                    || (fuel ? "Petrol station" : "Charging station")
                        out.push({ address: { text: title }, sub: fuel ? _fuelSub(r, t, title) : _chargerSub(r, t, title),
                                   coordinate: c, _dist: here.distanceTo(c), kw: fuel ? 0 : _chargerKw(t) })
                    }
                } catch (err) { mlog("stations parse err " + err) }
            } else {
                mlog("stations http " + xhr.status)
            }
            out.sort(function(a, b) { return a._dist - b._dist })
            stationModel = out.slice(0, 30)
            if (km < stationRadiusKm && out.length < 8) {
                stationWiden.start()
            } else {
                stationSearching = false
                mlog((fuel ? "petrol stations" : "chargers") + " within " + km + " km: " + out.length)
            }
        }
        xhr.open("GET", url); xhr.send()
    }
    // Street and area of a hit, without its name.
    function _stationWhere(r) {
        return (r.display_name || "").split(",").slice(r.name ? 1 : 0, 3).join(",").trim()
    }
    function _chargerSub(r, t, title) {
        var who = t.operator || t.network || t.brand || "", kw = _chargerKw(t), bits = []
        if (kw > 0) bits.push((kw >= 10 ? Math.round(kw) : kw.toFixed(1)) + " kW")
        if (t.capacity) bits.push(t.capacity + (t.capacity === "1" ? " point" : " points"))
        if (who && who !== title) bits.push(who)
        return bits.join(" · ") || _stationWhere(r)     // no details at all: where it is
    }
    function _fuelSub(r, t, title) {
        var bits = []
        if (t.brand && title.toLowerCase().indexOf(t.brand.toLowerCase()) < 0) bits.push(t.brand)
        if (t.opening_hours === "24/7") bits.push("24/7")
        var where = _stationWhere(r)
        if (where) bits.push(where)
        return bits.join(" · ")
    }
    // Highest charging power (kW) from the OSM tags: socket:<type>:output or
    // charging_station:output, e.g. "150 kW", "11+22kW", "22 kW;50 kW", "11000 W".
    function _chargerKw(t) {
        var best = 0
        for (var k in t) {
            if (!/(^socket:.*:output$)|(^charging_station:output$)/.test(k)) continue
            var re = /([0-9]+(?:[.,][0-9]+)?)\s*(kW|kVA|W)?/gi, m
            while ((m = re.exec(String(t[k]))) !== null) {
                var v = parseFloat(m[1].replace(",", "."))
                if ((m[2] && m[2].toLowerCase() === "w") || v >= 1000) v /= 1000
                if (v > best && v < 1000) best = v
            }
        }
        return best
    }

    // A stop on the way: navigateVia() routes to a station while remembering the
    // trip's real destination in finalDest. When that leg ends (arrival or
    // stopped by hand) it moves to resumeDest, which CarMain offers as
    // "Continue to …" until tapped or dismissed. Any other navigateTo drops it.
    property var finalDest: null      // {coord, label} while heading to the stop
    property var resumeDest: null     // {coord, label} after the leg to the stop ended
    property string stopKind: "charging"   // what the stop is for: "charging" or "fuel"
    function navigateVia(coord, label, kind) { _requestTrip(coord, label, true, kind) }
    function resumeTrip() {
        var r = resumeDest
        if (r) _requestTrip(r.coord, r.label, false)
    }
    function navigateTo(coord, label) { _requestTrip(coord, label, false) }
    // Asks for the way to a place and drives it once it is here. Until then,
    // and when there is none, all stays as it was: the trip being driven with
    // its destination, or the offer to continue one. (Changed at once, a
    // failed request left the old turns under the new place's name, and lost
    // the trip that was to be continued.)
    property int _tripGen: 0
    property bool tripBusy: false     // the route is on its way
    property bool tripFailed: false   // there was none; until noticed, or for a while
    property string tripLabel: ""     // the place asked for
    Timer {
        interval: 12000
        running: tm.tripFailed
        onTriggered: tm.tripFailed = false
    }
    function _dropTripRequest() { ++_tripGen; tripBusy = false; tripFailed = false }
    function _requestTrip(coord, label, via, kind) {
        if (!coord || !coord.isValid) return
        _dropPreview()
        pin = null
        if (!follow) recenter()
        _dropTripRequest()
        var gen = _tripGen, dest = _copyCoord(coord)
        tripLabel = label || ""
        tripBusy = true
        _fetchRoutes(hereCoord(), dest, { bearing: _headingNow(), alts: 0 }, function(routes) {
            if (gen !== _tripGen) return
            tripBusy = false
            if (!routes.length) {
                tripFailed = true
                mlog("no route to the new destination" + (navigating ? "; the trip goes on as it was" : ""))
                return
            }
            finalDest = !via ? null
                      : finalDest || ((navigating && _destCoord)
                                      ? { coord: _destCoord, label: destinationLabel } : null)
            if (via) stopKind = kind || "charging"
            resumeDest = null
            destinationLabel = label || ""
            _destCoord = dest
            ++_routeGen             // a route still on its way is for the trip before
            _rerouting = false
            _applyRoute(routes[0])
        })
    }

    // --- the way to a place, shown before it is driven ---
    // previewTo() asks for the routes there, the best and up to two others,
    // and lays them out whole. One is picked (selectPreview, or a tap on its
    // line: previewTapAt) and startPreview() drives it; cancelPreview() goes
    // back to what was. previewAuto: the route starts by itself after a few
    // seconds (the card in MapChrome counts them down) unless the map or
    // the list is touched first. A route being driven stays in use until
    // another one is started.
    property var previewDest: null          // the place (a coordinate); null = no preview
    property string previewLabel: ""
    property var previewRoutes: []          // parsed routes, the router's best first
    property int previewSel: 0
    property bool previewBusy: false        // the routes are on their way
    property bool previewAuto: false
    property string previewNote: ""         // "No route found"
    readonly property bool previewing: previewDest !== null
    property int _previewGen: 0
    // A previewed route was started: its place, for the recent destinations.
    signal previewStarted(string label, double latitude, double longitude)

    function previewTo(coord, label, auto) {
        if (!coord || !coord.isValid) return
        var gen = ++_previewGen, from = hereCoord()
        _dropTripRequest()        // this is what is wanted now
        clearPin()
        previewDest = _copyCoord(coord); previewLabel = label || ""
        previewRoutes = []; previewSel = 0; previewNote = ""
        previewBusy = true
        previewAuto = auto === true
        _fitLines([[[from.longitude, from.latitude], [coord.longitude, coord.latitude]]])
        _fetchRoutes(from, previewDest, { bearing: _headingNow(), alts: 2 }, function(routes) {
            if (gen !== _previewGen) return
            previewBusy = false
            if (!routes.length) { previewNote = "No route found"; previewAuto = false; return }
            routes = routes.slice(0, 3)
            previewRoutes = routes
            var lines = [[[from.longitude, from.latitude]]]
            for (var i = 0; i < routes.length; i++) lines.push(routes[i].coords)
            _fitLines(lines)
            mlog("preview: " + routes.length + " route" + (routes.length === 1 ? "" : "s") + ", the first "
                 + _fmtDist(routes[0].distance) + " in " + _fmtTime(routes[0].duration))
        })
    }
    function selectPreview(i) {
        previewAuto = false
        if (i >= 0 && i < previewRoutes.length) previewSel = i
    }
    // A tap on the map at (x, y): picks the route whose line is under it.
    function previewTapAt(x, y) {
        if (!previewing || previewRoutes.length < 2) return
        var c = coordAt(x, y), reach = c.distanceTo(coordAt(x + Math.max(24, _u * 0.05), y))
        var ds = [], best = -1
        for (var i = 0; i < previewRoutes.length; i++) {
            var rc = previewRoutes[i].coords
            ds.push(_segNear(rc, c.longitude, c.latitude, 0, rc.length - 1).d)
            if (ds[i] <= reach && (best < 0 || ds[i] < ds[best])) best = i
        }
        // Where the routes share the road, the chosen one keeps it.
        if (best < 0 || best === previewSel || ds[previewSel] <= ds[best] + 15) return
        selectPreview(best)
    }
    function _dropPreview() {
        ++_previewGen
        previewDest = null; previewRoutes = []; previewSel = 0
        previewBusy = false; previewAuto = false; previewNote = ""
    }
    function cancelPreview() {
        if (!previewing) return
        _dropPreview()
        recenter()
    }
    function startPreview() {
        if (!previewing || previewSel >= previewRoutes.length) return
        var rt = previewRoutes[previewSel], dest = previewDest, label = previewLabel
        _dropPreview()
        _dropTripRequest()
        recenter()
        finalDest = null; resumeDest = null
        destinationLabel = label
        _destCoord = dest
        _offCount = 0
        ++_routeGen                 // a route still on its way is for the trip before
        _rerouting = false
        _applyRoute(rt)
        previewStarted(label, dest.latitude, dest.longitude)
    }

    // --- a place picked on the map (a long press) ---
    // {coord, title, sub, label}: named from OpenStreetMap once the answer is
    // in ("Dropped pin" and the coordinates until then, and where there is
    // no name to be had).
    property var pin: null
    property int _pinGen: 0
    function dropPin(x, y) {
        var c = coordAt(x, y), gen = ++_pinGen
        if (!c.isValid) return
        previewAuto = false
        var spot = c.latitude.toFixed(5) + ", " + c.longitude.toFixed(5)
        pin = { coord: c, title: "Dropped pin", sub: spot, label: "Dropped pin, " + spot }
        _geoSend("https://nominatim.openstreetmap.org/reverse?format=jsonv2&addressdetails=1&zoom=18&lat="
                 + c.latitude.toFixed(6) + "&lon=" + c.longitude.toFixed(6), function(r) {
            if (gen !== _pinGen || !pin || !r || r.error) return
            var nm = _geoNames(r, 0)
            if (nm.title) pin = { coord: c, title: nm.title, sub: nm.sub, label: nm.label }
        })
    }
    function clearPin() { ++_pinGen; pin = null }

    // The driver looked around the map while the car was moving and let it
    // be: after a while the view goes back to the car by itself. Not from a
    // preview or a dropped pin, which wait for an answer.
    property double _touchedAt: 0
    onCenterLatChanged: if (!follow) _touchedAt = Date.now()
    onCenterLonChanged: if (!follow) _touchedAt = Date.now()
    Timer {
        interval: 2000; repeat: true
        running: tm.panned && tm.navigating && !tm.previewing && tm.pin === null
        onTriggered: if (tm.speedKmh >= 10 && Date.now() - tm._touchedAt > 20000) tm.recenter()
    }

    // Current travel heading (degrees, 0=N) when GPS reports one, else -1.
    // Where we are (GPS, else the map centre).
    function hereCoord() {
        return (_fix.latitudeValid && _fix.longitudeValid)
               ? _copyCoord(_fix.coordinate) : QtPositioning.coordinate(centerLat, centerLon)
    }
    // The GPS position's coordinate is a live reference that follows the GPS: copy
    // it before keeping it anywhere.
    function _copyCoord(c) { return QtPositioning.coordinate(c.latitude, c.longitude) }
    function _headingNow() {
        return _fix.directionValid ? _fix.direction : -1
    }

    // What to keep off the route (car Settings): "toll", "motorway", "ferry",
    // comma-separated. TomTom takes them as a preference. An OSRM server only
    // knows them when its profile was built for it (the public ones are
    // not): a refusal is remembered and the route asked for without.
    property string avoid: (typeof carScreen !== "undefined" && carScreen && carScreen.routeAvoid)
                           ? carScreen.routeAvoid : ""
    property bool avoidRefused: false
    onAvoidChanged: avoidRefused = false
    onRoutingUrlChanged: avoidRefused = false
    function _avoidWords() {
        return avoid.split(",").filter(function(w) { return w === "toll" || w === "motorway" || w === "ferry" })
    }

    // One JSON request with a deadline (Qt 5.6 requests never time out by
    // themselves): cb(data, xhr), data null when it failed, xhr null when
    // the deadline passed.
    property var _reqs: []
    Timer {
        id: reqWatch; interval: 1000; repeat: true
        onTriggered: {
            var now = Date.now(), list = tm._reqs
            tm._reqs = []
            for (var i = 0; i < list.length; i++) {
                var r = list[i]
                if (r.done) continue
                if (now < r.until) { tm._reqs.push(r); continue }
                r.done = true
                r.xhr.abort()
                r.cb(null, null)
            }
            if (!tm._reqs.length) stop()
        }
    }
    function _getJson(url, timeoutMs, cb) {
        var xhr = new XMLHttpRequest(), rec = { xhr: xhr, until: Date.now() + timeoutMs, done: false, cb: cb }
        xhr.onreadystatechange = function() {
            if (xhr.readyState !== XMLHttpRequest.DONE || rec.done) return
            rec.done = true
            var data = null
            if (xhr.status === 200) { try { data = JSON.parse(xhr.responseText) } catch (e) { data = null } }
            cb(data, xhr)
        }
        xhr.open("GET", url); xhr.send()
        _reqs.push(rec)
        reqWatch.start()
    }

    // The route request behind re-routing.
    function _requestRoute(from, coord, bearing) {
        var gen = ++_routeGen
        from = _copyCoord(from); coord = _copyCoord(coord)
        _fetchRoutes(from, coord, { bearing: bearing === undefined ? -1 : bearing, alts: 0 }, function(routes) {
            if (gen !== _routeGen) return
            _rerouting = false
            if (!routes.length) { summary = "No route"; return }
            _applyRoute(routes[0])
        })
    }
    // Asks the router for the way from `from` to `to`: cb(routes) with the
    // parsed routes (see _parseOsrm), the best first; none when there is no
    // way or no answer. TomTom when it is the chosen router (and OSRM when
    // that fails), else OSRM. o = {bearing, alts}:
    // `bearing` (>=0) is our heading: the router then starts on the road we
    // are actually travelling on, in our direction, not merely the nearest
    // road. Without it, just after leaving the planned road the start snaps
    // back onto it and the route leads back to the original one.
    // `alts`: how many other routes to ask for besides the best.
    function _fetchRoutes(from, to, o, cb) {
        if (!_ttRouting) { _fetchOsrm(from, to, o, cb); return }
        _fetchTomTom(from, to, o, function(routes, why) {
            if (routes.length) { cb(routes); return }
            mlog("TomTom routing " + why + ": using the OSRM server")
            _fetchOsrm(from, to, o, cb)
        })
    }
    function _usableRoute(rt) { return rt.coords.length > 1 && rt.steps.length > 0 }
    // o.plain: nothing but the route (a server that takes no alternatives);
    // o.noAvoid: there is no way that keeps off what `avoid` names.
    function _fetchOsrm(from, to, o, cb) {
        var useBearing = o.bearing >= 0
        var words = (o.noAvoid || avoidRefused) ? [] : _avoidWords()
        var params = "overview=full&geometries=geojson&steps=true&continue_straight=false"
        if (useBearing)
            params += "&bearings=" + Math.round(o.bearing) + ",90;" // start heading ±90°, destination free
        if (o.alts > 0 && !o.plain) params += "&alternatives=" + o.alts
        if (words.length) params += "&exclude=" + words.join(",")
        var url = routeUrl(from.longitude + "," + from.latitude + ";" + to.longitude + "," + to.latitude, params)
        _getJson(url, 20000, function(data, xhr) {
            if (data && data.routes && data.routes.length > 0) {
                var out = []
                for (var i = 0; i < data.routes.length; i++) out.push(_parseOsrm(data.routes[i]))
                out = out.filter(_usableRoute)
                if (out.length) { cb(out); return }
            }
            if (!xhr) { mlog("route: no answer in 20 s"); cb([]); return }
            var code = ""
            try { code = JSON.parse(xhr.responseText).code || "" } catch (e) { }
            // Out of reach, overloaded or broken (or a WiFi's sign-in page in
            // its place): that says nothing about what was asked, and asking
            // for less would not help.
            if (xhr.status === 0 || xhr.status === 429 || xhr.status >= 500
                    || (xhr.status === 200 && (code === "" || code === "Ok"))) {
                mlog("route: " + (xhr.status === 0 ? "the server is out of reach"
                                  : xhr.status === 200 ? "no route in the server's answer"
                                  : "the server answered HTTP " + xhr.status))
                cb([])
                return
            }
            // "InvalidValue": the server's profile has no such classes.
            if (words.length && (code === "NoRoute" || code === "InvalidValue")) {
                if (code === "InvalidValue") avoidRefused = true
                mlog("route: " + (code === "NoRoute" ? "no way that avoids " : "this server cannot avoid ")
                     + words.join(", ") + ", asking without")
                _fetchOsrm(from, to, { bearing: o.bearing, alts: o.alts, plain: o.plain, noAvoid: true }, cb)
            } else if (useBearing) {
                // No road matched our heading (noisy GPS / odd geometry): retry
                // unconstrained rather than fail.
                mlog("route: no segment for heading, retrying without bearing")
                _fetchOsrm(from, to, { bearing: -1, alts: o.alts, plain: o.plain, noAvoid: o.noAvoid }, cb)
            } else if (o.alts > 0 && !o.plain) {
                _fetchOsrm(from, to, { bearing: -1, alts: 0, plain: true, noAvoid: o.noAvoid }, cb)
            } else if (words.length) {
                // Another kind of server may refuse in its own words. Not
                // remembered: it may have been about something else.
                mlog("route http " + xhr.status + (code ? ", " + code : "") + ": asking without avoiding "
                     + words.join(", "))
                _fetchOsrm(from, to, { bearing: -1, alts: 0, plain: true, noAvoid: true }, cb)
            } else {
                mlog("route http " + xhr.status + (code ? ", " + code : ""))
                cb([])
            }
        })
    }

    // --- TomTom routing: routes and arrival times that follow live traffic.
    // Uses the traffic key. Instructions come coded (we word them ourselves,
    // like the OSRM ones), with the lanes at each maneuver and the slow
    // stretches of the route. ---
    function _ttUrl(from, to, params) {
        var words = _avoidWords(), av = ""
        var names = { toll: "tollRoads", motorway: "motorways", ferry: "ferries" }
        for (var i = 0; i < words.length; i++) av += "&avoid=" + names[words[i]]
        return "https://api.tomtom.com/routing/1/calculateRoute/"
             + from.latitude.toFixed(6) + "," + from.longitude.toFixed(6) + ":"
             + to.latitude.toFixed(6) + "," + to.longitude.toFixed(6)
             + "/json?key=" + encodeURIComponent(trafficKey)
             + "&traffic=true&travelMode=car&instructionsType=coded&sectionType=traffic&sectionType=lanes&sectionType=tunnel"
             + av + params
    }
    // "HTTP 403, Forbidden" for the log; never the request itself (its key).
    function _ttFailure(xhr) {
        var code = ""
        try { code = JSON.parse(xhr.responseText).detailedError.code || "" } catch (e) { }
        return "HTTP " + xhr.status + (code ? ", " + code : "")
    }
    // cb(routes, why): no routes and the reason when it failed.
    function _fetchTomTom(from, to, o, cb) {
        var extra = o.bearing >= 0 ? "&vehicleHeading=" + (Math.round(o.bearing) % 360) : ""
        if (o.alts > 0) extra += "&maxAlternatives=" + Math.min(5, o.alts)
        _getJson(_ttUrl(from, to, extra), 12000, function(data, xhr) {
            if (!data || !data.routes || !data.routes.length) {
                cb([], xhr ? "failed (" + _ttFailure(xhr) + ")" : "gave no answer in 12 s")
                return
            }
            var out = []
            for (var i = 0; i < data.routes.length; i++) out.push(_parseTomTom(data.routes[i]))
            out = out.filter(_usableRoute)
            cb(out, out.length ? "" : "gave a route without a line or turns")
        })
    }

    // A TomTom route as _applyRoute takes it.
    function _parseTomTom(r) {
        var coords = [], i, legs = r.legs || []
        for (var l = 0; l < legs.length; l++) {
            var pts = legs[l].points || []
            for (i = 0; i < pts.length; i++) coords.push([pts[i].longitude, pts[i].latitude])
        }
        var sum = r.summary || {}, secs = r.sections || [], lanes = [], jams = [], tunnels = []
        for (i = 0; i < secs.length; i++) {
            var sc = secs[i]
            if (sc.sectionType === "LANES") lanes.push(sc)
            else if (sc.sectionType === "TUNNEL") tunnels.push({ a: sc.startPointIndex, b: sc.endPointIndex })
            else if (sc.sectionType === "TRAFFIC" && sc.endPointIndex > sc.startPointIndex
                     && (sc.simpleCategory === "JAM" || sc.delayInSeconds > 0))
                jams.push({ a: sc.startPointIndex, b: sc.endPointIndex,
                            mag: sc.magnitudeOfDelay || 0, delay: sc.delayInSeconds || 0 })
        }
        var ins = (r.guidance && r.guidance.instructions) || [], steps = []
        for (i = 0; i < ins.length; i++) {
            var n = ins[i]
            if (!n.point) continue
            var next = i + 1 < ins.length ? ins[i + 1].routeOffsetInMeters : sum.lengthInMeters
            steps.push({ text: _ttText(n), label: _ttLabel(n), dir: _ttDir(n),
                         lon: n.point.longitude, lat: n.point.latitude,
                         dist: Math.max(0, (next || 0) - (n.routeOffsetInMeters || 0)),
                         t: n.travelTimeInSeconds || 0, idx: n.pointIndex || 0,
                         navType: _ttNavType(n), exit: n.roundaboutExitNumber || 0, rb: _ttRoundabout(n),
                         road: n.street || (n.roadNumbers && n.roadNumbers.length ? n.roadNumbers[0] : ""),
                         lanes: _ttLanes(lanes, n) })
        }
        return { coords: coords, steps: steps, distance: sum.lengthInMeters || 0,
                 duration: sum.travelTimeInSeconds || 0, delay: sum.trafficDelayInSeconds || 0,
                 jams: jams, tunnels: tunnels, tt: true, via: _viaOf(steps) }
    }
    function _ttSide(n) {   // -1 left, 1 right, for the maneuvers that only say "exit" or "ramp"
        var a = n.turnAngleInDecimalDegrees || 0
        return a < 0 ? -1 : (a > 0 ? 1 : (n.drivingSide === "LEFT" ? -1 : 1))
    }
    // TomTom roundabout instruction -> nextRoundabout's shape (null for the rest).
    function _ttRoundabout(n) {
        var base = ({ "ROUNDABOUT_CROSS": 0, "ROUNDABOUT_RIGHT": 90,
                      "ROUNDABOUT_LEFT": -90, "ROUNDABOUT_BACK": 180 })[n.maneuver]
        if (base === undefined) return null
        var a = n.turnAngleInDecimalDegrees
        return { exit: n.roundaboutExitNumber || 0,
                 angle: Math.round(typeof a === "number" && a !== 0 ? a : base),
                 cw: n.drivingSide === "LEFT" }
    }
    // TomTom maneuver -> the turn card's arrow (see _dirOf).
    function _ttDir(n) {
        switch (n.maneuver) {
        case "TURN_RIGHT": case "ARRIVE_RIGHT": return 4
        case "BEAR_RIGHT": case "KEEP_RIGHT": case "MOTORWAY_EXIT_RIGHT": return 3
        case "SHARP_RIGHT": return 5
        case "TURN_LEFT": case "ARRIVE_LEFT": return 9
        case "BEAR_LEFT": case "KEEP_LEFT": case "MOTORWAY_EXIT_LEFT": return 10
        case "SHARP_LEFT": return 8
        case "MAKE_UTURN": case "TRY_MAKE_UTURN": return 6
        case "ROUNDABOUT_CROSS": case "ROUNDABOUT_RIGHT": case "ROUNDABOUT_LEFT": case "ROUNDABOUT_BACK":
            return n.drivingSide === "LEFT" ? 9 : 4
        case "TAKE_EXIT": case "ENTER_MOTORWAY": case "ENTER_FREEWAY": case "ENTER_HIGHWAY":
        case "ENTRANCE_RAMP": case "SWITCH_PARALLEL_ROAD": case "SWITCH_MAIN_ROAD":
            return _ttSide(n) < 0 ? 10 : 3
        default: return 1
        }
    }
    // TomTom maneuver -> Android Auto NavigationType (see _navTypeOf).
    function _ttNavType(n) {
        var rightHand = n.drivingSide !== "LEFT", left = _ttSide(n) < 0
        switch (n.maneuver) {
        case "DEPART": return 1
        case "ARRIVE": return 39
        case "ARRIVE_LEFT": return 41
        case "ARRIVE_RIGHT": return 42
        case "KEEP_LEFT": return n.junctionType === "BIFURCATION" ? 25 : 3
        case "KEEP_RIGHT": return n.junctionType === "BIFURCATION" ? 26 : 4
        case "BEAR_LEFT": return 5
        case "BEAR_RIGHT": return 6
        case "TURN_LEFT": return 7
        case "TURN_RIGHT": return 8
        case "SHARP_LEFT": return 9
        case "SHARP_RIGHT": return 10
        case "MAKE_UTURN": case "TRY_MAKE_UTURN": return rightHand ? 11 : 12
        case "ENTER_MOTORWAY": case "ENTER_FREEWAY": case "ENTER_HIGHWAY": case "ENTRANCE_RAMP":
            return left ? 13 : 14
        case "TAKE_EXIT": return left ? 21 : 22
        case "MOTORWAY_EXIT_LEFT": return 21
        case "MOTORWAY_EXIT_RIGHT": return 22
        case "SWITCH_PARALLEL_ROAD": case "SWITCH_MAIN_ROAD": return left ? 3 : 4
        case "TAKE_FERRY": return 37
        case "ROUNDABOUT_CROSS": case "ROUNDABOUT_RIGHT": case "ROUNDABOUT_LEFT": case "ROUNDABOUT_BACK":
            return rightHand ? 34 : 32
        default: return 36
        }
    }
    // The instruction in the words the OSRM steps use (see _stepText).
    function _ttText(n) {
        var name = n.street || (n.roadNumbers && n.roadNumbers.length ? n.roadNumbers[0] : "")
        var sign = n.signpostText || ""
        var onto = name ? " onto " + name : (sign ? " toward " + sign : "")
        switch (n.maneuver) {
        case "DEPART": return "Head out" + (name ? " on " + name : "")
        case "ARRIVE": return "Arrive at destination"
        case "ARRIVE_LEFT": return "Arrive at destination, on the left"
        case "ARRIVE_RIGHT": return "Arrive at destination, on the right"
        case "FOLLOW": return "Continue" + (name ? " on " + name : (sign ? " toward " + sign : ""))
        case "KEEP_RIGHT": return "Keep right" + onto
        case "KEEP_LEFT": return "Keep left" + onto
        case "BEAR_RIGHT": return "Turn slight right" + onto
        case "BEAR_LEFT": return "Turn slight left" + onto
        case "TURN_RIGHT": return "Turn right" + onto
        case "TURN_LEFT": return "Turn left" + onto
        case "SHARP_RIGHT": return "Turn sharp right" + onto
        case "SHARP_LEFT": return "Turn sharp left" + onto
        case "MAKE_UTURN": case "TRY_MAKE_UTURN": return "Make a U-turn" + onto
        case "ENTER_MOTORWAY": case "ENTER_FREEWAY": case "ENTER_HIGHWAY": case "ENTRANCE_RAMP":
            return "Take the ramp" + onto
        case "TAKE_EXIT": case "MOTORWAY_EXIT_LEFT": case "MOTORWAY_EXIT_RIGHT":
            return "Take " + (n.exitNumber ? "exit " + n.exitNumber : "the exit")
                 + (sign ? " toward " + sign : onto)
        case "TAKE_FERRY": return "Take the ferry"
        case "SWITCH_PARALLEL_ROAD": return "Switch to the parallel road"
        case "SWITCH_MAIN_ROAD": return "Switch to the main road"
        case "ROUNDABOUT_CROSS": case "ROUNDABOUT_RIGHT": case "ROUNDABOUT_LEFT": case "ROUNDABOUT_BACK":
            var ex = n.roundaboutExitNumber || 0
            var nth = ex === 1 ? "1st" : ex === 2 ? "2nd" : ex === 3 ? "3rd" : ex + "th"
            return "At the roundabout, " + (ex > 0 ? "take the " + nth + " exit" : "exit") + onto
        default: return "Continue" + onto
        }
    }
    function _ttLabel(n) {
        if (!n.exitNumber || !/EXIT/.test(n.maneuver || "")) return ""
        var where = n.signpostText || n.street || (n.roadNumbers && n.roadNumbers.length ? n.roadNumbers[0] : "")
        return "Exit " + n.exitNumber + (where ? " · " + where : "")
    }
    // The lanes leading up to an instruction's point, as _lanesOf gives them.
    function _ttLanes(sections, n) {
        var at = n.pointIndex, found = null
        for (var i = 0; i < sections.length; i++)
            if (at >= sections[i].startPointIndex && at <= sections[i].endPointIndex + 1) found = sections[i]
        if (!found || !found.lanes) return []
        var shapes = { STRAIGHT: 1, SLIGHT_LEFT: 2, SLIGHT_RIGHT: 3, LEFT: 4, RIGHT: 5,
                       SHARP_LEFT: 6, SHARP_RIGHT: 7, LEFT_U_TURN: 8, RIGHT_U_TURN: 9 }
        var out = []
        for (i = 0; i < found.lanes.length; i++) {
            var ln = found.lanes[i], ds = ln.directions || [], dirs = []
            for (var j = 0; j < ds.length; j++)
                dirs.push({ shape: shapes[ds[j]] || 0, hl: ln.follow === ds[j] })
            if (!dirs.length) dirs.push({ shape: 0, hl: false })
            out.push(dirs)
        }
        return out
    }

    // Traffic on the way. Every few minutes (longer on a long trip) the rest
    // of the route goes back to TomTom as the reference: the answer is that
    // same route with the traffic as it is now, which replaces ours (its
    // arrival time, its slow stretches), and up to two other routes. One
    // that saves enough time is offered (fasterRoute); nothing changes the
    // road being driven unless the driver takes it.
    property double _trafficAt: 0          // when the route's traffic was last asked for (ms)
    property var _trafficXhr: null
    property double _trafficSent: 0
    property double _fasterMutedUntil: 0   // no new offer before this (ms) ...
    property int _fasterShown: 0           // ... unless it saves 3 min more than this one did (s)
    Timer {
        interval: 20000; repeat: true
        running: tm.navigating && tm._routeTT
        onTriggered: tm._trafficTick()
    }
    function _trafficEvery() { return Math.max(5, Math.min(15, remainingM / 40000)) * 60000 }
    function _trafficTick() {
        var now = Date.now()
        if (_trafficXhr && now - _trafficSent > 25000) {   // no timeout in Qt 5.6
            var x = _trafficXhr; _trafficXhr = null; x.abort()
            mlog("traffic update: no answer in 25 s")
        }
        if (fasterRoute && now > fasterRoute.until) fasterRoute = null
        if (_trafficXhr || _rerouting || _offCount > 0 || !_ttRouting || !_destCoord
                || remainingM < 3000 || now - _trafficAt < _trafficEvery())
            return
        var p = _fix
        if (p.latitudeValid && p.longitudeValid) _refreshTraffic(_copyCoord(p.coordinate))
    }
    function _refreshTraffic(here) {
        var c = _routeCoords
        if (!_onRoute || _routeAt + 2 >= c.length) return
        // The reference: the route from the point just ahead of the car (one
        // behind it sends the reconstruction on a detour), thinned to a
        // point every 60-150 m so a long trip stays a small request.
        var from = _routeAt + 1, left = _routeCum[c.length - 1] - _routeCum[from]
        var gap = Math.max(60, Math.min(150, left / 3000)), pts = [], last = -1
        for (var i = from; i < c.length; i++) {
            if (last >= 0 && i < c.length - 1 && _routeCum[i] - _routeCum[last] < gap) continue
            pts.push({ latitude: c[i][1], longitude: c[i][0] })
            last = i
        }
        var expect = left + _metres(here.longitude, here.latitude, c[from][0], c[from][1])
        var mps = Math.max(0, speedKmh) / 3.6, gen = _routeGen
        var xhr = new XMLHttpRequest()
        _trafficXhr = xhr; _trafficSent = Date.now(); _trafficAt = _trafficSent
        xhr.onreadystatechange = function() {
            if (xhr.readyState !== XMLHttpRequest.DONE || xhr !== _trafficXhr) return
            _trafficXhr = null
            if (gen !== _routeGen || !navigating) return       // a new route since
            var data = null
            if (xhr.status === 200) { try { data = JSON.parse(xhr.responseText) } catch (e) { data = null } }
            if (!data || !data.routes || !data.routes.length) {
                mlog("traffic update failed (" + _ttFailure(xhr) + ")")
                _trafficAt = Date.now() - _trafficEvery() + 120000     // again in 2 min
                return
            }
            _applyTraffic(data.routes, expect)
        }
        xhr.open("POST", _ttUrl(here, _destCoord, "&maxAlternatives=2&alternativeType=anyRoute&minDeviationTime=20"
                                                  + "&minDeviationDistance=" + Math.round(Math.max(400, mps * 25))))
        xhr.setRequestHeader("Content-Type", "application/json")
        xhr.send(JSON.stringify({ supportingPoints: pts }))
    }
    function _applyTraffic(routes, expect) {
        var ref = _parseTomTom(routes[0])
        // Ours only if it is as long as what is left of ours.
        if (Math.abs(ref.distance - expect) > Math.max(300, expect * 0.02) || ref.steps.length === 0) {
            mlog("traffic update: got a different route back (" + _fmtDist(ref.distance) + " for our "
                 + _fmtDist(expect) + "), left as it was")
            return
        }
        var was = remainingS
        _applyRoute(ref, true)
        var best = null, now = Date.now()
        for (var i = 1; i < routes.length; i++) {
            var s = routes[i].summary || {}
            if (!s.travelTimeInSeconds || !(s.deviationDistance > 150)) continue
            if (!best || s.travelTimeInSeconds < best.summary.travelTimeInSeconds) best = routes[i]
        }
        var save = best ? ref.duration - best.summary.travelTimeInSeconds : 0
        var need = Math.max(120, Math.min(300, ref.duration * 0.04))
        mlog("traffic update: " + _fmtTime(remainingS) + " left (was " + _fmtTime(was) + "), "
             + Math.round(trafficDelayS / 60) + " min of it traffic, " + _jams.length + " slow stretches"
             + (best ? "; another route " + (save >= 0 ? "saves " + Math.round(save) : "costs " + Math.round(-save)) + " s" : ""))
        if (best && save >= need && (now >= _fasterMutedUntil || save >= _fasterShown + 180)) {
            var dt = best.summary.deviationTime || 60
            fasterRoute = { saveS: Math.round(save), inM: Math.round(best.summary.deviationDistance),
                            until: now + Math.max(15, Math.min(90, dt - 10)) * 1000,
                            route: _parseTomTom(best) }
            _fasterShown = fasterRoute.saveS
            _fasterMutedUntil = now + 15 * 60000
        } else {
            fasterRoute = null
        }
    }
    function takeFasterRoute() {
        var f = fasterRoute
        fasterRoute = null
        if (!f || !navigating || !_destCoord) return
        var here = hereCoord(), c = f.route.coords
        // Still on the part it shares with ours: switch at once. Else ask
        // for the best route from where the car is now.
        var seg = _segNear(c, here.longitude, here.latitude, 0, _reachIndex(c, f.inM + 1500))
        if (seg.d <= offRouteM) {
            ++_routeGen
            mlog("faster route taken: saves " + Math.round(f.saveS / 60) + " min")
            _applyRoute(f.route, true, f.inM + 1500)
        } else {
            mlog("faster route taken past its start: routing from here")
            summary = "Rerouting…"
            _requestRoute(here, _destCoord, _headingNow())
        }
    }
    function dismissFasterRoute() { fasterRoute = null }

    // Metres between two points close to each other.
    function _metres(lon1, lat1, lon2, lat2) {
        var k = Math.cos(lat1 * Math.PI / 180), dx = (lon2 - lon1) * k, dy = lat2 - lat1
        return Math.sqrt(dx * dx + dy * dy) * 111320
    }
    // The segment of polyline c (between points `at` and at + 1, searched
    // from..to) nearest to a position, how far along the segment that is (t,
    // 0 to 1) and its distance in metres.
    function _segNear(c, lon, lat, from, to) {
        var k = Math.cos(lat * Math.PI / 180), best = -1, at = from, bt = 0
        for (var i = from; i < to && i + 1 < c.length; i++) {
            var ax = (c[i][0] - lon) * k, ay = c[i][1] - lat
            var bx = (c[i + 1][0] - lon) * k, by = c[i + 1][1] - lat
            var dx = bx - ax, dy = by - ay, len = dx * dx + dy * dy
            var t = len > 0 ? Math.max(0, Math.min(1, -(ax * dx + ay * dy) / len)) : 0
            var px = ax + dx * t, py = ay + dy * t, d = px * px + py * py
            if (best < 0 || d < best) { best = d; at = i; bt = t }
        }
        return { at: at, t: bt, d: best < 0 ? 1e9 : Math.sqrt(best) * 111320 }
    }
    // How far along polyline c a car at this position is: {at, t, d} like
    // _segNear(), but where the line passes the place more than once (there
    // and back on one road, a U-turn) the part that runs the car's way
    // counts, and of several of those the first. d is 1e9 when none does.
    function _progressOn(c, lon, lat, from, to) {
        var heading = _headingNow(), k = Math.cos(lat * Math.PI / 180), i, best = -1
        var end = Math.min(to, c.length - 1), dist = []
        for (i = from; i < end; i++) {
            var dx = (c[i + 1][0] - c[i][0]) * k, dy = c[i + 1][1] - c[i][1]
            var d = -1
            if (dx !== 0 || dy !== 0) {
                var off = heading < 0 ? 0 : Math.abs(Math.atan2(dx, dy) * 180 / Math.PI - heading) % 360
                if (off > 180) off = 360 - off
                if (off <= 100) d = _segNear(c, lon, lat, i, i + 1).d
            }
            dist.push(d)
            if (d >= 0 && (best < 0 || d < best)) best = d
        }
        if (best >= 0)
            for (i = 0; i < dist.length; i++)
                if (dist[i] >= 0 && dist[i] <= best + 10) {
                    // From the first that will do on to where it is nearest:
                    // on a line of short pieces that is some pieces later.
                    while (i + 1 < dist.length && dist[i + 1] >= 0 && dist[i + 1] <= dist[i]) i++
                    return _segNear(c, lon, lat, from + i, from + i + 1)
                }
        return { at: from, t: 0, d: 1e9 }
    }
    // The index of the point `m` metres along polyline c.
    function _reachIndex(c, m) {
        var run = 0
        for (var i = 1; i < c.length; i++) {
            run += _metres(c[i - 1][0], c[i - 1][1], c[i][0], c[i][1])
            if (run >= m) return i
        }
        return c.length - 1
    }

    // The last point of the route no further along than m metres.
    function _cumIndex(m) {
        var lo = 0, hi = _routeCum.length - 1
        while (lo < hi) {
            var mid = Math.ceil((lo + hi) / 2)
            if (_routeCum[mid] <= m) lo = mid
            else hi = mid - 1
        }
        return lo
    }
    // Metres along the route of what _segNear() found.
    function _metresAt(seg) {
        var a = _routeCum[seg.at], b = _routeCum[Math.min(seg.at + 1, _routeCum.length - 1)]
        return a + (b - a) * seg.t
    }
    // ... and of step i's maneuver.
    function _stepM(i) {
        var idx = _steps[i].idx
        return idx === undefined || !_routeCum.length ? _progM : _routeCum[Math.min(idx, _routeCum.length - 1)]
    }

    // --- the car's GPS or the phone's ---
    // "car" and "phone" take that one alone. "auto" takes the car's, whose
    // antenna sees more sky and which often counts on in a tunnel, once it
    // has agreed with the phone's for a few seconds: nothing in what the car
    // sends says how old it is. The phone's GPS goes on being the check, and
    // steps in when the car's stops, hangs or is somewhere else. With no GPS
    // on the phone (switched off, no sky) the car's is taken as it is.
    property string positionSource: (typeof carScreen !== "undefined" && carScreen && carScreen.positionSource)
                                    ? carScreen.positionSource : "auto"
    property string positionFrom: ""      // whose the last position was: "car", "phone", "" = none yet
    property bool _useCar: false
    property var _carPos: null            // the position in use, when it is the car's
    property var _carLast: null           // the car's last one: {c, at}, and the last one looked at:
    property var _carSeen: null
    property var _phone: null             // the phone's last good one: {c, at, acc, mps}
    property int _carAgree: 0             // looks in a row that agree with the phone, that don't,
    property int _carBad: 0
    property int _carJumps: 0             // and that are out of reach of the one before
    property int _carNeed: 3              // how many must agree; more after it was dropped
    property real _carDir: -1
    property var _carDirAt: null
    property real _apartSum: 0            // car to phone, for the log
    property int _apartN: 0
    property double _apartAt: 0
    readonly property var _nowhere: ({ latitudeValid: false, longitudeValid: false, directionValid: false, direction: 0,
                                       speedValid: false, speed: -1, horizontalAccuracyValid: false,
                                       coordinate: QtPositioning.coordinate(0, 0) })
    onPositionSourceChanged: _resetSource()
    Connections {
        target: (typeof carScreen !== "undefined" && carScreen) ? carScreen : null
        ignoreUnknownSignals: true
        onCarFix: tm._gotCarFix(latitude, longitude, accuracy, speed, bearing)
    }
    Timer {
        interval: 1000; repeat: true
        running: tm._useCar && tm.positionSource === "auto"
        onTriggered: tm._carTick()
    }
    function _resetSource() {
        _useCar = false; _carPos = null; positionFrom = ""
        _carLast = null; _carSeen = null; _phone = null; _carDir = -1; _carDirAt = null
        _carAgree = 0; _carBad = 0; _carJumps = 0; _carNeed = 3; _apartSum = 0; _apartN = 0
        mlog("position from " + (positionSource === "auto" ? "the car or the phone" : "the " + positionSource + " only"))
    }
    function _phoneNow() { return _phone && Date.now() - _phone.at < 3000 ? _phone : null }
    // As fast as anything but the car's position says: does it have to change?
    function _movingMps() {
        var ph = _phoneNow()
        return Math.max(_carSpeedGood ? carSpeed : 0, ph ? ph.mps : 0)
    }
    function _gotPhoneFix(p) {
        if (positionSource === "car") return
        var acc = p.horizontalAccuracyValid ? p.horizontalAccuracy : 0
        if (p.latitudeValid && p.longitudeValid && acc <= 50)
            _phone = { c: _copyCoord(p.coordinate), at: Date.now(), acc: acc, mps: p.speedValid && p.speed > 0 ? p.speed : 0 }
        if (_useCar && _carBad === 0 && Date.now() - _carLast.at < 3000) return
        _gotFix(p)
    }
    function _gotCarFix(lat, lon, acc, speed, bearing) {
        if (positionSource === "phone") return
        var now = Date.now(), c = QtPositioning.coordinate(lat, lon), last = _carLast
        // The same place again while the car moves is an old one: it ages
        // until _carTick() drops it.
        if (last && last.c.latitude === lat && last.c.longitude === lon && _movingMps() >= 3) return
        if (last && now - last.at > 3000) _carAgree = 0
        _carLast = { c: c, at: now }
        // Some cars send many a second; one is enough.
        var seen = _carSeen
        if (seen && now - seen.at < 900) return
        if (seen && c.distanceTo(seen.c) > 100 + (now - seen.at) * 0.07 && ++_carJumps < 4) return
        _carJumps = 0
        _carSeen = _carLast
        // Without a heading: the way it went.
        if (bearing >= 0) _carDir = bearing
        else if (!_carDirAt) _carDirAt = c
        else if (c.distanceTo(_carDirAt) >= 8) { _carDir = _azimuth(_carDirAt, c); _carDirAt = c }
        var mps = speed >= 0 ? speed : carSpeed
        if (positionSource === "auto" && !_judgeCar(c, acc, mps, now)) return
        if (!_useCar) { _useCar = true; mlog("using the car's GPS") }
        _gotFix({ car: true, latitudeValid: true, longitudeValid: true, coordinate: c,
                  directionValid: _carDir >= 0 && (mps < 0 || mps >= 0.8), direction: Math.max(0, _carDir),
                  speedValid: mps >= 0, speed: mps, ownSpeed: speed >= 0,
                  horizontalAccuracyValid: acc >= 0, horizontalAccuracy: acc })
    }
    function _azimuth(a, b) {
        return (Math.atan2((b.longitude - a.longitude) * Math.cos(a.latitude * Math.PI / 180), b.latitude - a.latitude)
                * 180 / Math.PI + 360) % 360
    }
    // Automatic: may this position of the car's be used?
    function _judgeCar(c, acc, mps, now) {
        var ph = _phoneNow()
        // In and around a tunnel the phone is not the one to ask.
        if (ph && navigating && (_onRoute || _est) && _tunnelAt(_progM, 100, 150)) ph = null
        if (!ph) {
            _carBad = 0
            // None at all, or for a while: longer when it had shown the car's to be wrong.
            return _useCar || !_phone || now - _phone.at > (_carNeed > 3 ? 60000 : 5000)
        }
        // Up to 2 s between the two, and what each says of itself.
        var d = c.distanceTo(ph.c)
        if (acc > 50 || d > 40 + 2 * Math.max(ph.mps, mps) + ph.acc + Math.max(0, acc)) {
            _carAgree = 0
            if (_useCar && ++_carBad >= 5)
                _dropCar(acc > 50 ? "it is only accurate to " + Math.round(acc) + " m" : Math.round(d) + " m from the phone's")
            return false
        }
        _carBad = 0
        _apartSum += d; ++_apartN
        if (now - _apartAt > 300000) {
            if (_apartAt) mlog("car and phone GPS " + (_apartSum / _apartN).toFixed(0) + " m apart on average")
            _apartAt = now; _apartSum = 0; _apartN = 0
        }
        return ++_carAgree >= _carNeed || _useCar
    }
    function _carTick() {
        if (!_carLast || Date.now() - _carLast.at < 3000) return
        // Standing still it may have nothing new to say.
        if (Math.max(_movingMps(), carSpeed < 0 && !_phoneNow() ? _gpsMps : 0) >= 2) _dropCar("no new position for 3 s")
    }
    function _dropCar(why) {
        _useCar = false
        _carAgree = 0; _carBad = 0; _carNeed = 10
        mlog("not using the car's GPS: " + why)
    }

    // --- no GPS on the route: tunnels ---
    // Where the car is, for everything on this map: the GPS position, or while
    // there is none worth having, an estimate with the same fields. A route
    // says where the road goes, so how far the car has come is enough: it is
    // moved along the line at its own speed (the car's sensor; without one,
    // the last GPS speed). Off a route there is no estimate.
    property var _est: null
    readonly property var _fix: _est || _carPos || (positionSource === "car" ? _nowhere : gps.position)
    property bool estimated: false        // for more than a moment: the marker shows it
    // The car's own speed in m/s, -1 when it doesn't report one.
    property real carSpeed: (typeof carScreen !== "undefined" && carScreen && carScreen.carSpeed !== undefined)
                            ? carScreen.carSpeed : -1
    property real _carScale: 1            // GPS speed / car speed, learnt while there is GPS
    property int _carOdd: 0               // readings in a row that GPS contradicts
    property real _gpsMps: 0              // speed of the last good fix
    property double _gpsAt: 0             // ... and when it came (ms)
    property double _estAt: 0             // up to when the way is accounted for (ms)
    property real _estRun: 0              // metres estimated since the last good fix
    property real _estPast: 0             // ... of them outside any known tunnel
    property double _estHeldAt: 0         // the estimate went as far as it may (ms), or 0
    property double _estEndAt: 0
    property int _estStep: 0              // _curStep when GPS went
    property double _estFrom: 0           // when GPS went (ms)
    property real _slackM: 0              // GPS is back: how wrong the estimate may have been (m)
    property var _tunnels: null           // [{a, b}] metres along the route; null = the server doesn't say
    Timer {
        interval: 1000; repeat: true
        running: tm.navigating
        onTriggered: tm._estTick()
    }

    readonly property bool _carSpeedGood: carSpeed >= 0 && _carOdd < 5
    function _speedNow() { return _carSpeedGood ? carSpeed * _carScale : _gpsMps }
    // Holds the car's speed against the GPS one: a few percent apart is the
    // car's calibration and is taken along. Anything else five times in a row
    // (a sensor stuck at 0, another unit) and it isn't used until it fits.
    function _learnCarSpeed(mps) {
        if (carSpeed < 0 || mps < 8) return
        var r = carSpeed > 0 ? mps / carSpeed : 0
        if (r > 0.8 && r < 1.25) { _carOdd = 0; _carScale += (r - _carScale) * 0.05 }
        else if (++_carOdd === 5) mlog("the car's speed doesn't fit the GPS one: not used")
    }
    // The tunnel at m metres along the route, or one that starts within
    // `before` metres or ended within `after`.
    function _tunnelAt(m, before, after) {
        for (var i = 0; _tunnels && i < _tunnels.length; i++)
            if (m >= _tunnels[i].a - before && m <= _tunnels[i].b + (after || 0)) return _tunnels[i]
        return null
    }
    // On the route, or within the first fixes after an estimate.
    function _canEstimate() {
        return navigating && _progKnown && _routeCum.length > 1
               && (_est !== null || _onRoute || (_slackM > 0 && _offCount < 3))
    }
    // Is a fix worth more than the estimate? Without satellites the phone
    // sends positions off by hundreds of metres (from the mobile network), or
    // the last one again; the route would be given up for them.
    function _fixUsable(p) {
        if (!_canEstimate() || (_estHeldAt > 0 && Date.now() - _estHeldAt > 60000)) return true
        // Stricter about it in a tunnel and at its ends.
        var t = _tunnelAt(_progM, 100, _est || _slackM > 0 ? 300 : 0)
        if (p.horizontalAccuracyValid && p.horizontalAccuracy > (t && !p.car ? 50 : 150)) return false
        // The car's may count on in there, or wander off; the road doesn't.
        if (p.car && t && !_phoneNow() && _distanceToRoute(p.coordinate) > offRouteM) return false
        return !(_carSpeedGood && _speedNow() >= 3 && _lastSeen && p.coordinate.latitude === _lastSeen.latitude
                 && p.coordinate.longitude === _lastSeen.longitude)
    }
    property var _lastSeen: null
    function _gotFix(p) {
        if (!p.latitudeValid || !p.longitudeValid || !_fixUsable(p)) { _estimate(); return }
        // Remember the position for the next start, at most once a minute.
        if (typeof carScreen !== "undefined" && carScreen && carScreen.lastFix !== undefined
                && Date.now() - _fixSavedAt > 60000) {
            _fixSavedAt = Date.now()
            carScreen.lastFix = Qt.point(p.coordinate.latitude, p.coordinate.longitude)
        }
        if (!_fixLogged) {
            _fixLogged = true
            mlog((p.car ? "car " : "") + "GPS fix " + p.coordinate.latitude.toFixed(4) + "," + p.coordinate.longitude.toFixed(4))
            // Now that we know where we are, zoom from the wide "waiting"
            // view to a street-level driving zoom (unless a route already
            // set its own zoom).
            if (!navigating && zoom < drivingZoom)
                zoom = drivingZoom
        }
        _carPos = p.car ? p : null
        positionFrom = p.car ? "car" : "phone"
        if (p.speedValid && p.speed >= 0) {
            _gpsMps = p.speed
            if (!p.car || p.ownSpeed) _learnCarSpeed(p.speed)
        }
        _lastSeen = _copyCoord(p.coordinate)
        _gpsAt = Date.now(); _estAt = _gpsAt
        if (_est) {
            _slackM = 50 + _estRun * (_carSpeedGood ? 0.1 : 0.5)
            _estEndAt = _gpsAt
            _est = null
            estimated = false
        }
        _moveTo(p)
    }
    function _estTick() {
        if (_est || Date.now() - _gpsAt >= (_tunnelAt(_progM, 150) ? 1500 : 2000)) _estimate()
    }
    // Moves the car on along the route by the time since it was last moved.
    function _estimate() {
        var now = Date.now(), dt = Math.min(10, (now - _estAt) / 1000), mps = _speedNow()
        _estAt = now
        if (!_canEstimate() || (!_est && mps < 1.5)) return     // standing still: nothing to estimate
        if (!_est) {
            if (_slackM === 0) { _estRun = 0; _estPast = 0; _estStep = _curStep; _estFrom = _gpsAt }
            _slackM = 0; _estHeldAt = 0
        }
        // How far it may go: to the end of a tunnel, and a while after it
        // until the GPS has found itself. Without tunnels on record as far as
        // the longest ones. Then it waits there.
        var t = _tunnelAt(_progM, 300), most = _carSpeedGood ? (_tunnels ? 2000 : 25000) : (_tunnels ? 250 : 3000)
        var d = Math.min(mps * dt, Math.max(0, _routeCum[_routeCum.length - 1] - _progM))
        if (t) _estPast = 0
        else { d = Math.min(d, Math.max(0, most - _estPast)); _estPast += d }
        if (d > 0) _estHeldAt = 0
        else if (mps >= 1.5 && !_estHeldAt) { _estHeldAt = now; mlog("no GPS: the estimate waits here") }
        _progM += d; _estRun += d
        if (!estimated && now - _estFrom > 3000) {
            estimated = true
            mlog("no GPS: following the route at " + (_carSpeedGood ? "the car's" : "the last known") + " speed, "
                 + Math.round(mps * 3.6) + " km/h" + (t ? "; " + _fmtDist(t.b - _progM) + " to the end of the tunnel" : ""))
        }
        _est = _placeAt(_progM, mps)
        _moveTo(_est)
    }
    // The place m metres along the route, as a position.
    function _placeAt(m, mps) {
        var c = _routeCoords, i = Math.min(_cumIndex(m), c.length - 2), len = _routeCum[i + 1] - _routeCum[i]
        var k = len > 0 ? Math.min(1, (m - _routeCum[i]) / len) : 0, a = c[i], b = c[i + 1]
        var dir = len > 0 ? Math.atan2((b[0] - a[0]) * Math.cos(a[1] * Math.PI / 180), b[1] - a[1]) * 180 / Math.PI
                          : _dispHeading
        return { latitudeValid: true, longitudeValid: true, directionValid: true, direction: (dir + 360) % 360,
                 speedValid: _carSpeedGood, speed: mps, horizontalAccuracyValid: false,
                 coordinate: QtPositioning.coordinate(a[1] + (b[1] - a[1]) * k, a[0] + (b[0] - a[0]) * k) }
    }
    // The car is at p, a GPS position or an estimate.
    function _moveTo(p) {
        _carLat = p.coordinate.latitude
        _carLon = p.coordinate.longitude
        if (follow) {
            // First fix: snap instantly (don't animate a fly from Helsinki);
            // afterwards the Behavior glides the display centre between fixes.
            centerLat = p.coordinate.latitude
            centerLon = p.coordinate.longitude
            _resnapIfNeeded(p.coordinate)
        }
        _animatePan = true
        // Drive heading-up rotation; keep the last heading when stopped
        // (directionValid goes false at a standstill) so the map doesn't snap.
        if (p.directionValid)
            _dispHeading = p.direction
        // Current speed (m/s -> km/h). Clamp tiny GPS jitter to 0 so a
        // parked car reads 0, not 1-2 km/h of noise.
        if (p.speedValid && p.speed >= 0)
            speedKmh = p.speed < 0.8 ? 0 : Math.round(p.speed * 3.6)
        if (navigating) { _updateStep(); _autoZoom() }
        _checkSpeedLimit(p.coordinate)
    }

    // Follows the car along the route (_progM). Looked for only as far on as
    // it can have come since it was last seen: a route often comes by the same
    // place again (a loop, a parallel road, the other carriageway), and with a
    // GPS some 20 m off that later part can be the nearer one. The longer it
    // was out of sight (a tunnel), the further it may be. Beyond that it takes
    // three fixes in a row that move along the route together: the driver cut
    // a loop short. False when the car is not on the route.
    function _followRoute(here) {
        var c = _routeCoords
        if (c.length < 2 || _routeCum.length !== c.length) return false
        if (_est) {     // placed on it
            _routeAt = Math.min(_cumIndex(_progM), c.length - 2); _progAt = Date.now(); _progJump = null
            return true
        }
        var lon = here.longitude, lat = here.latitude, now = Date.now()
        var p = _fix, mps = Math.max(15, (p.speedValid && p.speed >= 0 ? p.speed : 30) * 1.5)
        function reach(since) { return 60 + Math.max(0, Math.min(600, (now - since) / 1000)) * mps }
        var ahead = reach(_progAt) + _slackM
        if (!_progKnown) ahead = Math.max(300, ahead)
        var end = Math.min(c.length - 1, _cumIndex(_progM + ahead) + 1)
        var seg = _progressOn(c, lon, lat, _cumIndex(_progM - Math.max(50, _slackM)), end)
        if (seg.d > offRouteM) {
            seg = _progressOn(c, lon, lat, end, c.length - 1)
            if (seg.d > offRouteM) { _progJump = null; return false }
            var m = _metresAt(seg), j = _progJump
            if (!j || m < j.m - 10 || m > j.m + reach(j.at)) j = { n: 0, from: m }
            _progJump = { n: j.n + 1, from: j.from, m: m, at: now }
            if (_progJump.n < 3 || m - j.from < 15) return false
            mlog("back on the route " + _fmtDist(m - _progM) + " further on")
        }
        _progM = _metresAt(seg); _progAt = now; _progKnown = true
        _progJump = null
        _routeAt = seg.at
        return true
    }

    // Recalculate the route from the current position when we have strayed off
    // the planned line (the driver took a different road). Rate-limited so GPS
    // jitter or a brief detour does not spam the routing service.
    function _reroute() {
        var p = _fix
        if (!p.latitudeValid || !p.longitudeValid || !_destCoord) return
        _rerouting = true
        _offCount = 0
        _lastReroute = Date.now()
        summary = "Rerouting…"
        if (typeof navBridge !== "undefined" && navBridge)
            navBridge.setRerouting(true) // cluster: "rerouting" until the new route arrives
        mlog("off route by >" + offRouteM + "m — rerouting from "
             + p.coordinate.latitude.toFixed(4) + "," + p.coordinate.longitude.toFixed(4)
             + " heading " + (p.directionValid ? Math.round(p.direction) : "n/a"))
        _requestRoute(p.coordinate, _destCoord, _headingNow())
    }

    // Shortest distance (metres) from a point to the route line: to its
    // segments, not its points (a TomTom route has few points on a straight
    // road). Looks around where the car was last; everywhere only if that
    // says it is off the route.
    function _distanceToRoute(here) {
        var c = _routeCoords, lon = here.longitude, lat = here.latitude
        var near = _segNear(c, lon, lat, Math.max(0, _routeAt - 10), Math.min(c.length - 1, _routeAt + 100))
        if (near.d > offRouteM) near = _segNear(c, lon, lat, 0, c.length - 1)
        return near.d
    }

    // The road a route spends most of its length on ("E 75"), to tell the
    // routes of a preview apart; "" when its steps name none.
    function _viaOf(steps) {
        var sum = {}, best = "", most = 0
        for (var i = 0; i < steps.length; i++) {
            var road = steps[i].road
            if (!road) continue
            sum[road] = (sum[road] || 0) + (steps[i].dist || 0)
            if (sum[road] > most) { most = sum[road]; best = road }
        }
        return best
    }

    // An OSRM route as _applyRoute takes it: {coords [[lon, lat]], steps,
    // distance m, duration s, delay s, jams, tt, via, tunnels: [{a, b}] route
    // points, left out when the server doesn't mark them}. A step: {text, dir, lon,
    // lat, dist: metres to the next step, t: seconds from the start, idx:
    // its route point, navType, exit, road, lanes, label}.
    function _parseOsrm(r) {
        var coords = (r.geometry && r.geometry.coordinates) ? r.geometry.coordinates : []
        var steps = [], t = 0, at = 0
        if (r.legs)
            for (var l = 0; l < r.legs.length; l++) {
                var sl = r.legs[l].steps || []
                for (var i = 0; i < sl.length; i++) {
                    var st = sl[i]
                    if (!st.maneuver || !st.maneuver.location) { t += st.duration || 0; continue }
                    // The maneuver's point on the line: the next one at its place.
                    var lon = st.maneuver.location[0], lat = st.maneuver.location[1]
                    for (var j = at; j < coords.length; j++)
                        if (Math.abs(coords[j][0] - lon) < 2e-6 && Math.abs(coords[j][1] - lat) < 2e-6) { at = j; break }
                    steps.push({ text: _stepText(st), label: "", dir: _dirOf(st.maneuver),
                                 lon: lon, lat: lat, dist: st.distance, t: t, idx: at,
                                 // for the instrument cluster (NavBridge.setUpcoming)
                                 navType: _navTypeOf(st), exit: st.maneuver.exit || 0, rb: _roundaboutOf(sl, i),
                                 road: st.name || "", lanes: _lanesOf(st) })
                    t += st.duration || 0
                }
            }
        return { coords: coords, steps: steps, distance: r.distance || 0, duration: r.duration || 0,
                 delay: 0, jams: [], tt: false, via: _viaOf(steps) }
    }

    // Takes a route into use. quiet: it replaces the one being driven (a
    // traffic update, a faster route), so the view is left alone. The car
    // may be past the route's first metres by the time it arrives (or, for a
    // faster route taken late, up to catchUpM along it): the steps already
    // behind it are skipped.
    function _applyRoute(rt, quiet, catchUpM) {
        var c = rt.coords, cum = [0], i
        for (i = 1; i < c.length; i++)
            cum.push(cum[i - 1] + _metres(c[i - 1][0], c[i - 1][1], c[i][0], c[i][1]))
        _routeCum = cum
        _routeCoords = c
        _tunnels = rt.tunnels ? rt.tunnels.map(function(t) {
            return { a: cum[Math.min(t.a, cum.length - 1)], b: cum[Math.min(t.b, cum.length - 1)] }
        }) : null
        _slackM = 0
        _routeAt = 0
        _progM = 0; _progAt = Date.now(); _progKnown = false; _onRoute = false; _progJump = null
        _jams = rt.jams; _delayTotal = rt.delay; _routeTT = rt.tt
        var first = 0, p = _fix
        if (p.latitudeValid && p.longitudeValid && c.length > 1) {
            var lon = p.coordinate.longitude, lat = p.coordinate.latitude
            var seg = _segNear(c, lon, lat, 0, _reachIndex(c, catchUpM || 300))
            // Further along than that when the answer took long (a weak
            // connection at speed): look at all of it, or the card would stay
            // on the first turn, long behind the car.
            if (seg.d > offRouteM) seg = _progressOn(c, lon, lat, 0, c.length - 1)
            if (seg.d <= offRouteM) {
                _routeAt = seg.at
                _progM = _metresAt(seg); _progKnown = true
                while (first < rt.steps.length - 1 && rt.steps[first].idx <= seg.at
                       && _metres(lon, lat, rt.steps[first].lon, rt.steps[first].lat) > 25)
                    first++
            }
        }
        if (_est && !_progKnown) { _est = null; estimated = false }
        _estStep = first
        _steps = rt.steps; _curStep = first; _offCount = 0; _passedFixes = 0
        _totalM = Math.round(rt.distance); _totalS = Math.round(rt.duration)
        remainingM = _totalM; remainingS = _totalS
        trafficDelayS = rt.delay
        etaText = Qt.formatTime(new Date(Date.now() + rt.duration * 1000), "hh:mm")
        summary = _fmtDist(rt.distance) + " · " + _fmtTime(rt.duration)
        _trafficAt = Date.now()
        _routeRev++
        if (!quiet) {
            fasterRoute = null
            _fasterMutedUntil = 0; _fasterShown = 0
            navigating = true
            if (follow && Date.now() >= _manualZoomUntil) zoom = navZoom
        }
        _updateStep()
        if (!quiet || catchUpM)
            mlog("route ready: " + c.length + " pts, " + rt.steps.length + " steps"
                 + (rt.tt ? ", from TomTom: " + _fmtTime(rt.duration) + " with " + Math.round(rt.delay / 60)
                            + " min of traffic, " + rt.jams.length + " slow stretches" : ""))
    }

    function clearRoute() {
        if (finalDest) { resumeDest = finalDest; finalDest = null }
        navigating = false
        _est = null; estimated = false; _slackM = 0; _tunnels = null
        ++_routeGen            // an answer still on its way is for nobody
        _dropTripRequest()
        _routeCoords = []; _steps = []; _curStep = 0; _destCoord = null
        _totalM = 0; _totalS = 0
        _jams = []; _delayTotal = 0; _routeTT = false; _routeCum = []; _routeRev++
        trafficDelayS = 0; fasterRoute = null
        summary = ""; nextInstruction = ""; nextDistance = ""; destinationLabel = ""; nextRoad = ""
        maneuverDir = 0; remainingM = 0; remainingS = 0; etaText = ""
        nextLanes = []; nextRoundabout = null
        if (!follow && !previewing) recenter()
        if (follow) zoom = drivingZoom
        if (typeof navBridge !== "undefined" && navBridge) {
            navBridge.setUpcoming([])
            navBridge.update(false, 0, "", "", "", 0, 0, 0, "")
        }
    }

    // Desk self-test (preview only): exercise geocoding + routing with no user
    // input so the preview PNG/log show whether the HTTP nav chain works.
    function _selfTest() {
        mlog("nav self-test: geocode + route from " + centerLat.toFixed(3) + "," + centerLon.toFixed(3))
        search("Helsinki central railway station")
        navigateTo(QtPositioning.coordinate(centerLat + 0.012, centerLon + 0.02), "Test destination")
    }

    property int _passedFixes: 0          // fixes in a row beyond the current maneuver

    // Forward-only step tracker + instrument-cluster feed.
    function _updateStep() {
        if (_steps.length === 0) return
        var p = _fix
        var here = (p.latitudeValid && p.longitudeValid) ? p.coordinate : null
        var thought = _progM
        _onRoute = here ? _followRoute(here) : false
        if (_slackM > 0 && _onRoute && !_est) {
            // GPS is back. Turns the estimate had already passed and the car
            // has not are shown again.
            while (_curStep > _estStep && _stepM(_curStep - 1) > _progM + 25) _curStep--
            if (_gpsAt - _estFrom > 3000)
                mlog("GPS is back after " + Math.round((_gpsAt - _estFrom) / 1000) + " s and " + Math.round(_estRun)
                     + " m: the estimate was " + Math.abs(Math.round(thought - _progM)) + " m "
                     + (thought >= _progM ? "ahead" : "behind"))
            _slackM = 0
        }
        // At the maneuver: near its place, and near it along the route too (a
        // later one can be close by, on a road the route comes back on).
        while (_curStep < _steps.length - 1 && here && _stepM(_curStep) <= _progM + 100
               && here.distanceTo(QtPositioning.coordinate(_steps[_curStep].lat, _steps[_curStep].lon)) < 25)
            _curStep++
        // Beyond it without having been seen within 25 m of it: a wide
        // junction, a fast motorway exit with one fix a second, no GPS in a
        // tunnel. The card would show that turn for the rest of the trip.
        // Twice in a row, for a single fix can be anywhere.
        if (here && _curStep < _steps.length - 1) {
            _passedFixes = _onRoute && _progM >= _stepM(_curStep) ? _passedFixes + 1 : 0
            if (_passedFixes >= 2) {
                _passedFixes = 0
                while (_curStep < _steps.length - 1 && _stepM(_curStep) <= _progM
                       && here.distanceTo(QtPositioning.coordinate(_steps[_curStep].lat, _steps[_curStep].lon)) > 25)
                    _curStep++
            }
        }
        var s = _steps[_curStep]
        maneuverDir = s.dir
        nextInstruction = s.text
        nextRoad = s.label || ""
        if (JSON.stringify(nextLanes) !== JSON.stringify(s.lanes || []))
            nextLanes = s.lanes || []
        if (JSON.stringify(nextRoundabout) !== JSON.stringify(s.rb || null))
            nextRoundabout = s.rb || null
        // Metres to the next maneuver along the road, not across country. Off
        // the route at least the straight line. Before the first fix the way
        // to the start is unknown: the card says how long the first leg is.
        var ahead = Math.max(0, _stepM(_curStep) - _progM)
        if (here && !_onRoute)
            ahead = Math.max(ahead, here.distanceTo(QtPositioning.coordinate(s.lat, s.lon)))
        ahead = Math.round(ahead)
        var dm = !here && _curStep === 0 ? s.dist : ahead
        nextDistance = _fmtDist(dm)
        // Live route-remaining = distance to the next maneuver + the length of
        // every step after it; remaining time scaled by that distance fraction.
        // Both shrink monotonically as we drive, so the arrival ETA stays sane.
        var rem = ahead
        for (var i = _curStep; i < _steps.length; i++) rem += _steps[i].dist
        remainingM = Math.round(rem)
        // Time left: what the route says is left after the next maneuver,
        // plus the share of the stretch leading up to it (so a jam further
        // on stays in the estimate until the car is through it).
        if (s.t !== undefined && _totalS > 0) {
            var before = _curStep > 0 ? _steps[_curStep - 1] : null
            var frac = (before && before.dist > 0) ? Math.min(1, ahead / before.dist) : 0
            remainingS = Math.max(0, Math.round(_totalS - s.t + (before ? (s.t - before.t) * frac : 0)))
        } else {
            remainingS = (_totalM > 0) ? Math.round(_totalS * remainingM / _totalM) : _totalS
        }
        if (_jams.length && here) {
            var late = 0
            for (var j = 0; j < _jams.length; j++) if (_jams[j].b > _routeAt) late += _jams[j].delay
            trafficDelayS = Math.min(late, remainingS)
        } else {
            trafficDelayS = (_totalS > 0) ? Math.round(_delayTotal * remainingS / _totalS) : 0
        }
        etaText = Qt.formatTime(new Date(Date.now() + remainingS * 1000), "hh:mm")
        summary = _fmtDist(remainingM) + " · " + _fmtTime(remainingS)
        if (typeof navBridge !== "undefined" && navBridge) {
            // The next (up to) 3 maneuvers for the cluster; the first is the one
            // nextInstruction/maneuverDir describe.
            var up = []
            for (var k = _curStep; k < _steps.length && up.length < 3; k++) {
                var sk = _steps[k]
                up.push({ type: sk.navType, exit: sk.exit, road: sk.road, text: sk.text, lanes: sk.lanes })
            }
            navBridge.setUpcoming(up)
            // Current road = the road the previous maneuver put us on.
            var curRoad = _curStep > 0 ? _steps[_curStep - 1].road : ""
            navBridge.update(navigating, maneuverDir, nextInstruction, curRoad,
                             destinationLabel, dm, remainingM, remainingS, etaText)
        }

        // Arrival: once we're on the final step and within the arrival radius of
        // the destination, end navigation automatically (no manual stop needed).
        // Or at the end of the route: a building can be further than that from
        // the road. An estimate is not sure enough of it.
        if (here && !_est && _destCoord && _curStep >= _steps.length - 1
                && (here.distanceTo(_destCoord) < arrivalM
                    || (_onRoute && _routeCum[_routeCum.length - 1] - _progM < 20))) {
            mlog("arrived at destination; ending navigation")
            clearRoute()
            return
        }

        // Off-route detection: if we are consistently far from the planned line,
        // recalculate from here. A few consecutive samples (GPS updates ~1 Hz)
        // plus a rate limit avoid re-routing on noise or a single lane change.
        // The first fixes after a tunnel are often off by a street.
        if (here && !_est && _routeCoords.length > 1 && !_rerouting) {
            if (_distanceToRoute(here) > offRouteM)
                _offCount++
            else
                _offCount = 0
            if (_offCount >= 3 && Date.now() - _estEndAt > 6000 && (Date.now() - _lastReroute) > 8000)
                _reroute()
        }
    }

    // OSRM maneuver (type + modifier) -> QtLocation RouteManeuver.Direction ints
    // (2-5 right family, 8-11 left, 6/7 u-turn, 0/1 straight) used by the arrow.
    function _dirOf(m) {
        var mod = m.modifier || ""
        if (m.type === "roundabout" || m.type === "rotary") return mod.indexOf("left") >= 0 ? 9 : 4
        switch (mod) {
        case "left": return 9
        case "slight left": return 10
        case "sharp left": return 8
        case "right": return 4
        case "slight right": return 3
        case "sharp right": return 5
        case "uturn": return 6
        default: return 1
        }
    }
    // OSRM roundabout step -> nextRoundabout's shape (null for other steps).
    // Where the road leaves the ring comes from the "exit roundabout" step
    // that follows: its bearing against the bearing the car arrives on.
    function _roundaboutOf(steps, i) {
        var st = steps[i], m = st.maneuver || {}
        if (m.type !== "roundabout" && m.type !== "rotary") return null
        var angle = null
        for (var j = i + 1; j < steps.length && j <= i + 2 && angle === null; j++) {
            var x = steps[j].maneuver || {}
            if ((x.type === "exit roundabout" || x.type === "exit rotary")
                    && typeof x.bearing_after === "number" && typeof m.bearing_before === "number") {
                angle = (x.bearing_after - m.bearing_before) % 360
                if (angle > 180) angle -= 360
                if (angle <= -180) angle += 360
            }
        }
        if (angle === null) {
            var byName = ({ "uturn": 180, "sharp right": 135, "right": 90, "slight right": 45, "straight": 0,
                            "slight left": -45, "left": -90, "sharp left": -135 })[m.modifier || ""]
            angle = byName === undefined ? 0 : byName
        }
        return { exit: m.exit || 0, angle: Math.round(angle), cw: st.driving_side === "left" }
    }
    // OSRM step -> Android Auto NavigationType (== Car App Library
    // Maneuver.TYPE_*), so the cluster gets the real maneuver: roundabouts with
    // their exit number, forks, ramps, merges, arrival side. U-turns and
    // roundabout direction follow the step's driving side.
    function _navTypeOf(st) {
        var m = st.maneuver || {}, mod = m.modifier || "", t = m.type || ""
        var rightHand = (st.driving_side || "right") !== "left"
        if (st.mode === "ferry") return 37                          // FERRY_BOAT
        function turn(base) {                                     // TURN_* family
            switch (mod) {
            case "slight left": return 5
            case "slight right": return 6
            case "left": return 7
            case "right": return 8
            case "sharp left": return 9
            case "sharp right": return 10
            case "uturn": return rightHand ? 11 : 12
            default: return base
            }
        }
        function ramp(off) {
            var left = mod.indexOf("left") >= 0
            if (off) return mod.indexOf("slight") >= 0 ? (left ? 21 : 22) : (left ? 23 : 24)
            if (mod.indexOf("slight") >= 0) return left ? 13 : 14
            if (mod.indexOf("sharp") >= 0) return left ? 17 : 18
            if (mod === "uturn") return rightHand ? 19 : 20
            return left ? 15 : (mod.indexOf("right") >= 0 ? 16 : 36)
        }
        switch (t) {
        case "depart": return 1                                      // DEPART
        case "arrive":
            return mod.indexOf("left") >= 0 ? 41 : (mod.indexOf("right") >= 0 ? 42 : 39)
        case "new name": return 2                                    // NAME_CHANGE
        case "fork":
            return mod.indexOf("left") >= 0 ? 25 : (mod.indexOf("right") >= 0 ? 26 : 36)
        case "merge":
            return mod.indexOf("left") >= 0 ? 27 : (mod.indexOf("right") >= 0 ? 28 : 29)
        case "on ramp": return ramp(false)
        case "off ramp": return ramp(true)
        case "roundabout": case "rotary":
            // ROUNDABOUT_ENTER_AND_EXIT_CCW (34) for right-hand traffic, _CW (32) otherwise
            return rightHand ? 34 : 32
        case "exit roundabout": case "exit rotary": return 31        // ROUNDABOUT_EXIT
        default: return turn(36)                                      // STRAIGHT
        }
    }
    // Lane guidance at a step's maneuver: OSRM puts the approach lanes on the
    // step's first intersection. Each lane -> [{shape, hl}], shape per
    // NavigationLaneDirection; hl marks directions usable for this maneuver.
    function _lanesOf(st) {
        var ints = st.intersections
        if (!ints || !ints.length || !ints[0].lanes) return []
        var mod = (st.maneuver && st.maneuver.modifier) || "straight"
        var rightHand = (st.driving_side || "right") !== "left"
        var shapes = { "straight": 1, "slight left": 2, "slight right": 3, "left": 4,
                       "right": 5, "sharp left": 6, "sharp right": 7,
                       "uturn": rightHand ? 8 : 9, "none": 0 }
        var out = []
        for (var i = 0; i < ints[0].lanes.length; i++) {
            var ln = ints[0].lanes[i], ind = ln.indications || ["none"]
            var match = ind.indexOf(mod) >= 0
            var dirs = []
            for (var j = 0; j < ind.length; j++) {
                var s = shapes[ind[j]]
                dirs.push({ shape: s === undefined ? 0 : s,
                            hl: !!ln.valid && (!match || ind[j] === mod) })
            }
            out.push(dirs)
        }
        return out
    }
    function _stepText(st) {
        var m = st.maneuver, mod = m.modifier || "", name = st.name || ""
        var onName = name ? " onto " + name : ""
        switch (m.type) {
        case "depart": return "Head out" + (name ? " on " + name : "")
        case "arrive": return "Arrive at destination"
        case "turn": case "end of road":
            return mod === "straight" ? "Continue" + onName : "Turn " + mod + onName
        case "exit roundabout": case "exit rotary": return "Exit the roundabout" + onName
        case "new name": return "Continue" + (name ? " on " + name : "")
        case "continue": return "Continue" + (mod ? " " + mod : "") + onName
        case "merge": return "Merge" + onName
        case "on ramp": return "Take the ramp" + onName
        case "off ramp": return "Take the exit" + onName
        case "fork": return "Keep " + (mod || "straight") + onName
        case "roundabout": case "rotary":
            var ex = m.exit || 0
            var nth = ex === 1 ? "1st" : ex === 2 ? "2nd" : ex === 3 ? "3rd" : ex + "th"
            return "At the roundabout, " + (ex > 0 ? "take the " + nth + " exit" : "exit") + onName
        default: return (mod ? "Turn " + mod : "Continue") + onName
        }
    }
    function _fmtDist(m) {
        if (m >= 1000) return (m / 1000).toFixed(m < 10000 ? 1 : 0) + " km"
        return Math.round(m / 10) * 10 + " m"
    }
    function _fmtTime(s) {
        var min = Math.round(s / 60)
        if (min >= 60) return Math.floor(min / 60) + " h " + (min % 60) + " min"
        return min + " min"
    }

    // --- Web-Mercator helpers (lon/lat <-> fractional tile coordinates) ---
    function lon2tx(lon, z) { return (lon + 180.0) / 360.0 * Math.pow(2, z) }
    function lat2ty(lat, z) {
        var r = lat * Math.PI / 180.0
        return (1.0 - Math.log(Math.tan(r) + 1.0 / Math.cos(r)) / Math.PI) / 2.0 * Math.pow(2, z)
    }

    // World-pixel coords. Everything in the tile layer is projected against the
    // snapped anchor (_rLat/_rLon); the layer is then translated by the offset to
    // the live display centre (_panX/_panY) so panning needs no tile rebuild.
    readonly property real _n: Math.pow(2, zoom)
    readonly property real _rcxWorld: lon2tx(_rLon, zoom) * tileSize
    readonly property real _rcyWorld: lat2ty(_rLat, zoom) * tileSize
    readonly property real _originX: _rcxWorld - _canvas / 2
    readonly property real _originY: _rcyWorld - _canvas / 2
    readonly property real _panX: _rcxWorld - lon2tx(centerLon, zoom) * tileSize
    readonly property real _panY: _rcyWorld - lat2ty(centerLat, zoom) * tileSize

    // Screen pixel (in the tile-layer frame) for a coordinate.
    function screenX(lon) { return lon2tx(lon, zoom) * tileSize - _originX }
    function screenY(lat) { return lat2ty(lat, zoom) * tileSize - _originY }

    // Re-anchor the tiles to the current car position once it has drifted ~a tile
    // from the anchor (so the sub-tile translate stays within the padded grid).
    function _resnapIfNeeded(c) {
        var ts = tileSize
        var dx = (lon2tx(c.longitude, zoom) - lon2tx(_rLon, zoom)) * ts
        var dy = (lat2ty(c.latitude, zoom) - lat2ty(_rLat, zoom)) * ts
        if (Math.abs(dx) > ts || Math.abs(dy) > ts || _tileCount === 0) {
            // Which way the margin leans: changed in place, so that it is
            // read by the grid this re-anchor builds and builds none itself.
            var moving = speedKmh >= 20, h = _dispHeading * Math.PI / 180
            _lead.x = moving ? Math.sin(h) : 0
            _lead.y = moving ? -Math.cos(h) : 0
            _rLat = c.latitude
            _rLon = c.longitude
        }
    }
    // The direction of travel as a unit vector on the map (x east, y south),
    // or 0, 0 when slow or parked.
    property var _lead: ({ x: 0, y: 0 })

    // Tiles covering the canvas + a margin (so a sub-anchor translate of up to
    // ~a tile still has tiles under the whole visible area, and tiles load
    // before they scroll into view). The margin is `pad` each side when
    // parked; on the move it leans the way the car is going: up to twice
    // `pad` ahead, half behind.
    // Past the provider's finest level the grid is that level, enlarged.
    // Returns {zoom, style, tiles, under}. A tile is {key, tx, ty, size, tz,
    // txw, url}: cell (tx, ty) of `size` screen pixels, showing tile tz/txw/ty.
    // under = what is drawn beneath the grid: coarser stored tiles for the
    // cells whose own tile isn't stored, and the backdrop (see below).
    // Stored tiles are day tiles in normal resolution. With night-style or
    // double-resolution tiles the grid takes those from the network, and a
    // stored tile goes underneath (dimmed at night: `dim`) for when the
    // network has nothing. style: 1 = night tiles, + 2 = double resolution.
    function buildTiles(lat, lon, z, pad, rev) {
        var dark = _nightTiles, dim = dark ? 0.32 : 0, net = dark || _hiRes
        var style = (dark ? 1 : 0) + (_hiRes ? 2 : 0)
        if (width <= 0 || height <= 0) return { zoom: z, style: style, tiles: [], under: [] }
        var dz = levelFor(z), n = Math.pow(2, dz)
        var cs = tileSize * Math.pow(2, z - dz)           // one cell on screen
        var ox = lon2tx(lon, z) * tileSize - _canvas / 2
        var oy = lat2ty(lat, z) * tileSize - _canvas / 2
        var lx = pad * _lead.x, ly = pad * _lead.y, half = pad / 2
        var xa = Math.floor((ox - Math.max(half, pad - lx)) / cs)
        var xb = Math.floor((ox + _canvas + Math.max(half, pad + lx)) / cs)
        var ya = Math.floor((oy - Math.max(half, pad - ly)) / cs)
        var yb = Math.floor((oy + _canvas + Math.max(half, pad + ly)) / cs)
        var out = [], under = [], seen = {}, missing = 0
        for (var tx = xa; tx <= xb; tx++) {
            for (var ty = ya; ty <= yb; ty++) {
                if (ty < 0 || ty >= n) continue          // no wrap in Y
                var wx = ((tx % n) + n) % n               // wrap X around the globe
                var local = store ? store.lookup(dz, wx, ty) : ""
                out.push({ key: dz + "/" + tx + "/" + ty, tx: tx, ty: ty, size: cs,
                           tz: dz, txw: wx, url: (local && !net) ? local : tileSrc(dz, wx, ty) })
                if (local) {
                    if (net) under.push({ key: dz + "/" + tx + "/" + ty, tx: tx, ty: ty, size: cs, tz: dz,
                                           txw: wx, far: false, dim: dim, url: local })
                    continue
                }
                missing++
                if (!store) continue
                var az = store.ancestor(dz, wx, ty)
                if (az < 0) continue
                var f = Math.pow(2, dz - az), an = Math.pow(2, az)
                var atx = Math.floor(tx / f), aty = Math.floor(ty / f)
                var key = az + "/" + atx + "/" + aty
                if (seen[key]) continue
                seen[key] = true
                under.push({ key: key, tx: atx, ty: aty, size: f * cs, tz: az,
                             txw: ((atx % an) + an) % an, far: false, dim: dim,
                             url: store.lookup(az, ((atx % an) + an) % an, aty) })
            }
        }
        // Farthest from the centre first (see _applyGrid for why).
        var mx = (ox + _canvas / 2) / cs - 0.5, my = (oy + _canvas / 2) / cs - 0.5
        out.sort(function(a, b) {
            return (b.tx - mx) * (b.tx - mx) + (b.ty - my) * (b.ty - my)
                 - (a.tx - mx) * (a.tx - mx) - (a.ty - my) * (a.ty - my)
        })
        // The backdrop: the level two steps coarser, over the canvas and half
        // a canvas around it. It is a handful of tiles that stay valid for a
        // long stretch of road, so they are there before the car is: a grid
        // tile still on its way shows blurred instead of blank, and a zoom
        // step out lands on a map that is already drawn.
        // Tilted, it is also the far distance: everything the view shows
        // beyond the grid, where the perspective makes it small anyway.
        if ((missing > 0 || _reach > 0) && dz >= 2) {
            var bz = dz - 2, bn = Math.pow(2, bz), bs = cs * 4
            var bp = Math.max(_canvas / 2, _reach - _canvas / 2 + tileSize)
            var bxa = Math.floor((ox - bp) / bs), bxb = Math.floor((ox + _canvas + bp) / bs)
            var bya = Math.floor((oy - bp) / bs), byb = Math.floor((oy + _canvas + bp) / bs)
            for (var bx = bxa; bx <= bxb; bx++) {
                for (var by = bya; by <= byb; by++) {
                    if (by < 0 || by >= bn) continue
                    var bkey = bz + "/" + bx + "/" + by
                    if (seen[bkey]) continue
                    var bw = ((bx % bn) + bn) % bn
                    var stored = store ? store.lookup(bz, bw, by) : ""
                    under.push({ key: bkey, tx: bx, ty: by, size: bs, tz: bz, txw: bw, far: false,
                                 dim: stored ? dim : 0, url: stored || tileSrc(bz, bw, by) })
                }
            }
        }
        for (var u = 0; u < under.length; u++) {
            var r = under[u]
            r.far = r.tx * r.size >= ox + _canvas || (r.tx + 1) * r.size <= ox
                 || r.ty * r.size >= oy + _canvas || (r.ty + 1) * r.size <= oy
        }
        return { zoom: z, style: style, tiles: out, under: under }
    }
    readonly property var _grid: buildTiles(_rLat, _rLon, zoom, tileSize * 2, _storeRev)
    // A re-anchor changes the anchor's latitude and then its longitude, and
    // the grid in between is one nobody wants: only the last one is applied.
    // A zoom step or a change of style is applied at once, while the old
    // tiles still fit.
    on_GridChanged: {
        if (_grid.zoom !== _modelZoom || _grid.style !== _modelStyle) { gridTimer.stop(); _applyGrid(_grid) }
        else gridTimer.restart()
    }
    Timer { id: gridTimer; interval: 0; onTriggered: tm._applyGrid(tm._grid) }

    // The tiles on screen. The grid above is recomputed whenever the car has
    // moved a tile, but the models only gain the tiles that are new and lose
    // those that left: a tile that stays keeps its Image, so the map doesn't
    // reload (and blink) on every re-anchor. Each Image places itself from its
    // cell and the current origin.
    ListModel { id: tileModel }
    ListModel { id: underModel }
    // The previous zoom level, kept under the new one until that has loaded,
    // so a zoom step (by hand, or with speed while navigating) doesn't blank
    // the map either; likewise the day tiles when the night style comes on,
    // and the other way round. {tx, ty, size: the cell at zoom gz; tz; dim; url}.
    ListModel { id: ghostModel }
    property int _modelZoom: -1
    property int _modelStyle: 0
    readonly property int _tileCount: tileModel.count
    // Dropped once the new level is complete (or after 90 s on a dead network).
    property double _ghostSince: 0
    Timer {
        id: ghostTimer
        interval: 1500; repeat: true
        onTriggered: {
            var done = Date.now() - tm._ghostSince > 90000
            if (!done) {
                done = true
                for (var i = 0; i < tileRepeater.count && done; i++) {
                    var it = tileRepeater.itemAt(i)
                    done = !it || it.status !== Image.Loading
                }
            }
            if (done) { ghostModel.clear(); stop() }
        }
    }

    // Drops the rows that left, and returns those still to be added.
    function _syncModel(model, rows) {
        var want = {}, i, add = []
        for (i = 0; i < rows.length; i++) { rows[i].kept = false; want[rows[i].key] = rows[i] }
        for (i = model.count - 1; i >= 0; i--) {
            var cur = model.get(i), w = want[cur.key]
            if (!w) { model.remove(i); continue }
            if (cur.url !== w.url) model.setProperty(i, "url", w.url)
            w.kept = true
        }
        for (i = 0; i < rows.length; i++)
            if (!rows[i].kept) add.push(rows[i])
        return add
    }
    function _applyGrid(g) {
        if ((g.zoom !== _modelZoom || g.style !== _modelStyle) && tileModel.count > 0) {
            // Day tiles left under the night style are dimmed like the night
            // tint did; nothing else is.
            var toNight = (g.style & 1) === 1 && (_modelStyle & 1) === 0, same = g.style === _modelStyle
            // Created while the old Images still hold the pictures, so the
            // copies show at once.
            if (ghostModel.count > 400) ghostModel.clear()
            var from = [underModel, tileModel]
            for (var m = 0; m < 2; m++) {
                for (var i = 0; i < from[m].count; i++) {
                    var r = from[m].get(i)
                    ghostModel.append({ tx: r.tx, ty: r.ty, size: r.size, tz: r.tz, gz: _modelZoom,
                                        dim: toNight ? 0.32 : (same && r.dim ? r.dim : 0), url: r.url })
                }
            }
            _ghostSince = Date.now()
            ghostTimer.restart()
            tileModel.clear()
            underModel.clear()
        }
        _modelZoom = g.zoom
        _modelStyle = g.style
        // The image loader fetches the newest request first (Qt's pixmap
        // reader takes jobs from the end of its queue), so what matters most
        // is created last: the backdrop outside the canvas, then the grid
        // from its edge inwards, then the backdrop under the canvas.
        // A backdrop tile under the canvas that is still on its way was
        // asked for when it was outside, re-anchors ago, and waits behind
        // everything asked since (a coverage gap does that): it is asked for
        // again. Its Image has to be gone first, or the new one would only
        // join the old request where it stands, hence the timer.
        var i, near = {}, again = false
        for (i = 0; i < g.under.length; i++) near[g.under[i].key] = !g.under[i].far
        for (i = underModel.count - 1; i >= 0; i--) {
            var it = underRepeater.itemAt(i)
            if (it && it.status === Image.Loading && near[underModel.get(i).key]) {
                underModel.remove(i)
                again = true
            }
        }
        var under = _syncModel(underModel, g.under), tiles = _syncModel(tileModel, g.tiles)
        for (i = 0; i < under.length; i++) if (under[i].far) underModel.append(under[i])
        for (i = 0; i < tiles.length; i++) tileModel.append(tiles[i])
        if (again) { underTimer.restart(); return }
        for (i = 0; i < under.length; i++) if (!under[i].far) underModel.append(under[i])
    }
    Timer {
        id: underTimer
        interval: 30
        onTriggered: {
            var under = tm._syncModel(underModel, tm._grid.under), i
            for (i = 0; i < under.length; i++) if (under[i].far) underModel.append(under[i])
            for (i = 0; i < under.length; i++) if (!under[i].far) underModel.append(under[i])
        }
    }

    // Loading ahead. The grid's margin reaches a few hundred metres; where
    // the provider allows more (lookAhead), the tiles the car is about to
    // need are loaded before the grid gets there: along the route when one
    // is set, else straight on for a third of the time. They load into
    // Images that are never drawn, so when the grid asks for the same tile
    // it is already in memory (and in the disk cache).
    ListModel { id: aheadModel }          // {key, url}
    property int _routeAt: 0              // the route point nearest the car
    property int _aheadZoom: -1           // the zoom about to be switched to, or -1
    readonly property int _aheadMax: _hiRes ? 40 : 120    // tiles held ahead (30-40 MB)
    readonly property int _aheadCount: aheadModel.count

    function _advanceRoute(lon, lat) {
        var c = _routeCoords, k = Math.cos(lat * Math.PI / 180)
        function nearest(from, to) {
            var best = -1, at = from
            for (var i = from; i < to; i++) {
                var dx = (c[i][0] - lon) * k, dy = c[i][1] - lat, d = dx * dx + dy * dy
                if (best < 0 || d < best) { best = d; at = i }
            }
            return { at: at, d: best }
        }
        var n = nearest(Math.max(0, _routeAt - 5), Math.min(c.length, _routeAt + 80))
        if (n.d > 0.00002) n = nearest(0, c.length)      // ~500 m off: look everywhere
        _routeAt = n.at
    }

    // The tiles to hold ahead, most urgent first: [{key, url}].
    function _aheadWanted() {
        if (lookAhead <= 0 || !follow || width <= 0 || height <= 0) return []
        var z = _aheadZoom >= 0 ? _aheadZoom : zoom
        var dz = levelFor(z), n = Math.pow(2, dz)
        var here = hereCoord(), lat = here.latitude, lon = here.longitude
        var tileM = 40075016.7 * Math.cos(lat * Math.PI / 180) / n
        var mps = Math.max(0, speedKmh) / 3.6
        var path = [[lon2tx(lon, dz), lat2ty(lat, dz)]], reach, radius
        var view = Math.ceil(_canvas / 2 / (tileSize * Math.pow(2, z - dz)))
        if (navigating && _routeCoords.length > 1) {
            if (!_onRoute) _advanceRoute(lon, lat)
            reach = Math.max(600, Math.min(6000, mps * lookAhead)) / tileM
            radius = view
            // As much of the route as the backdrop's double reach needs.
            for (var i = _routeAt + 1, run = 0; i < _routeCoords.length && run < reach * 2; i++) {
                var pt = [lon2tx(_routeCoords[i][0], dz), lat2ty(_routeCoords[i][1], dz)]
                var last = path[path.length - 1]
                run += Math.sqrt((pt[0] - last[0]) * (pt[0] - last[0]) + (pt[1] - last[1]) * (pt[1] - last[1]))
                path.push(pt)
            }
        } else if (speedKmh >= 30) {
            var h = _dispHeading * Math.PI / 180
            reach = Math.min(3000, mps * lookAhead / 3) / tileM
            path.push([path[0][0] + Math.sin(h) * reach, path[0][1] - Math.cos(h) * reach])
            radius = Math.ceil(view / 2)
        } else {
            return []
        }

        // Walk the path in half-tile steps, collecting the tiles within the
        // view's radius: at level dz, and for twice the distance at the
        // backdrop's level.
        var have = {}, m
        for (m = 0; m < tileModel.count; m++) have[tileModel.get(m).key] = true
        for (m = 0; m < underModel.count; m++) have[underModel.get(m).key] = true
        function collect(lz, scale, r, limit, cap) {
            var seen = {}, rows = [], ln = Math.pow(2, lz), gone = 0, sample = 0
            function around(fx, fy) {
                var cx = Math.floor(fx / scale), cy = Math.floor(fy / scale)
                for (var dx = -r; dx <= r; dx++) for (var dy = -r; dy <= r; dy++) {
                    if (dx * dx + dy * dy > r * r + r) continue
                    var tx = cx + dx, ty = cy + dy, key = lz + "/" + tx + "/" + ty
                    if (seen[key] || ty < 0 || ty >= ln) continue
                    seen[key] = true
                    if (!have[key]) rows.push({ key: key, tx: ((tx % ln) + ln) % ln, ty: ty,
                                                rank: sample * 4096 + dx * dx + dy * dy })
                }
                sample++
            }
            for (var p = 1; p < path.length && gone < limit; p++) {
                var ax = path[p - 1][0], ay = path[p - 1][1], bx = path[p][0], by = path[p][1]
                var len = Math.sqrt((bx - ax) * (bx - ax) + (by - ay) * (by - ay))
                var steps = Math.max(1, Math.ceil(len / (0.5 * scale)))
                for (var s = (p === 1 ? 0 : 1); s <= steps && gone + len * s / steps <= limit; s++)
                    around(ax + (bx - ax) * s / steps, ay + (by - ay) * s / steps)
                gone += len
            }
            rows.sort(function(a, b) { return a.rank - b.rank })
            var out = []
            for (var q = 0; q < rows.length && out.length < cap; q++) {
                // On the phone already (day tiles in normal resolution: no
                // use to the night style or to double resolution).
                if (store && !_nightTiles && !_hiRes && store.lookup(lz, rows[q].tx, rows[q].ty)) continue
                out.push({ key: rows[q].key, url: tileSrc(lz, rows[q].tx, rows[q].ty) })
            }
            return out
        }
        var want = dz >= 2 ? collect(dz - 2, 4, Math.ceil(radius / 4) + 1, reach * 2, 30) : []
        return want.concat(collect(dz, 1, radius, reach, _aheadMax - want.length))
    }

    // Keeps aheadModel to what is wanted, a few requests at a time and only
    // while the grid itself has (almost) nothing left to load: the tiles on
    // screen come first.
    function _pumpAhead() {
        var want = _aheadWanted(), index = {}, i, loading = 0
        for (i = 0; i < want.length; i++) index[want[i].key] = true
        for (i = aheadModel.count - 1; i >= 0; i--) {
            if (!index[aheadModel.get(i).key]) { aheadModel.remove(i); continue }
            index[aheadModel.get(i).key] = false          // held already
        }
        if (want.length === 0) return
        for (i = 0; i < aheadRepeater.count; i++) {
            var a = aheadRepeater.itemAt(i)
            if (a && a.status === Image.Loading) loading++
        }
        var busy = 0
        for (i = 0; i < tileRepeater.count && busy <= 4; i++) {
            var t = tileRepeater.itemAt(i)
            if (t && t.status === Image.Loading) busy++
        }
        if (busy > 4) return
        // The newest request is fetched first, so the most urgent goes in last.
        var add = []
        for (i = 0; i < want.length && add.length < 6 - loading; i++)
            if (index[want[i].key]) add.push(want[i])
        for (i = add.length - 1; i >= 0; i--) aheadModel.append(add[i])
    }
    Timer {
        interval: 700; repeat: true
        running: tm.lookAhead > 0 || aheadModel.count > 0
        onTriggered: tm._pumpAhead()
    }
    Repeater {
        id: aheadRepeater
        model: aheadModel
        delegate: Image { visible: false; asynchronous: true; cache: true; source: model.url }
    }

    Rectangle { anchors.fill: parent; color: tm.night ? "#0b0f14" : "#aadaff" } // sea/void backdrop

    // Everything map-space (tiles, traffic, route, pins, car) lives here and
    // rotates as one unit: north-up = no rotation; heading-up = -heading so the
    // travel direction points up. Centred on the car (= the viewport centre).
    Item {
        id: mapContent
        width: tm._canvas; height: tm._canvas
        x: (tm.width - width) / 2 + tm.focusX
        y: (tm.height - height) / 2 + tm.focusY
        transformOrigin: Item.Center
        rotation: tm._rot
        Behavior on rotation { RotationAnimation { duration: 220; direction: RotationAnimation.Shortest } }
        // 3D: laid back about the screen's horizontal through the car (after
        // the heading rotation above), with QtQuick's perspective.
        transform: Rotation {
            origin.x: tm._canvas / 2; origin.y: tm._canvas / 2
            axis { x: 1; y: 0; z: 0 }
            angle: tm._tiltDeg
        }

    // Tiles + route + pins are built against the snapped anchor and translated by
    // the sub-anchor offset so the map glides between 1 Hz GPS fixes.
    Item {
        id: tileLayer
        width: tm._canvas; height: tm._canvas
        x: tm._panX; y: tm._panY

    // The previous zoom level, scaled to the current one (see ghostModel).
    Repeater {
        model: ghostModel
        delegate: Image {
            z: model.tz - 50      // finer above coarser, all below the grid
            readonly property real k: Math.pow(2, tm.zoom - model.gz)
            x: model.tx * model.size * k - tm._originX; y: model.ty * model.size * k - tm._originY
            width: model.size * k; height: model.size * k
            asynchronous: true
            cache: true
            smooth: true
            source: model.url
            opacity: status === Image.Ready ? 1 : 0
            Rectangle { anchors.fill: parent; color: "black"; opacity: model.dim; visible: model.dim > 0 }
        }
    }

    // Beneath the grid: the backdrop, and coarser stored tiles for the cells
    // that have none of their own. It is what shows until a network tile
    // arrives, and when the phone is offline outside the detail it has.
    Repeater {
        id: underRepeater
        model: underModel
        delegate: Image {
            z: model.tz - 100     // finer above coarser, all below the ghosts
            Rectangle { anchors.fill: parent; color: "black"; opacity: model.dim; visible: model.dim > 0 }
            x: model.tx * model.size - tm._originX; y: model.ty * model.size - tm._originY
            width: model.size; height: model.size
            asynchronous: true
            cache: true
            smooth: true
            source: model.url
            opacity: status === Image.Ready ? 1 : 0
        }
    }

    Repeater {
        id: tileRepeater
        model: tileModel
        delegate: Image {
            x: model.tx * model.size - tm._originX; y: model.ty * model.size - tm._originY
            width: model.size; height: model.size
            asynchronous: true
            cache: true
            source: model.url
            // Appears at once when ready (no fade).
            opacity: status === Image.Ready ? 1 : 0
            onStatusChanged: {
                if (status === Image.Error && !tm._tileErrLogged) {
                    tm._tileErrLogged = true
                    tm.mlog("TileMap tile ERROR: " + tm._tileName(source))
                } else if (status === Image.Ready && !tm._tilesOkLogged) {
                    tm._tilesOkLogged = true
                    tm.mlog("TileMap tiles loading OK")
                }
            }
        }
    }

    // Night tint over light tiles: for a provider with no night style.
    Rectangle {
        anchors.fill: parent
        color: "black"
        opacity: tm.night && !tm._nightTiles ? 0.32 : 0.0
        Behavior on opacity { NumberAnimation { duration: 250 } }
    }

    // Live traffic flow tiles (coloured roads: green=clear → red=jam), laid over
    // the base map and the night tint so the colours stay vivid. Same tile grid
    // as the base layer, so it covers exactly the on-screen area that follows the
    // car. Only requested when a TomTom key is set and the overlay is enabled.
    Repeater {
        model: (tm.trafficOn && tm.trafficKey) ? tileModel : null
        delegate: Item {
            x: model.tx * model.size - tm._originX; y: model.ty * model.size - tm._originY
            width: model.size; height: model.size
            Image {
                id: flowTile
                anchors.fill: parent
                visible: !tm.trafficSlowOnly      // else drawn by the shader below
                asynchronous: true; cache: true
                source: tm.trafficUrl(model.tz, model.txw, model.ty, model.size >= 2 * tm.tileSize)
                opacity: status === Image.Ready ? 1 : 0
                onStatusChanged: if (status === Image.Error && !tm._trafficErrLogged) {
                    tm._trafficErrLogged = true
                    tm.mlog("traffic tile ERROR (check the TomTom key): " + tm._tileName(source))
                }
            }
            // Slow roads only: the colours run from green over yellow (as much
            // green as red) to red, so a pixel goes when its green is more than
            // `cut` of its red. Greys (closed roads) stay.
            Loader {
                anchors.fill: parent
                active: tm.trafficSlowOnly && flowTile.status === Image.Ready
                sourceComponent: ShaderEffect {
                    property variant source: flowTile
                    property real cut: 0.78
                    fragmentShader: "
                        varying highp vec2 qt_TexCoord0;
                        uniform sampler2D source;
                        uniform lowp float qt_Opacity;
                        uniform mediump float cut;
                        void main() {
                            mediump vec4 c = texture2D(source, qt_TexCoord0);
                            mediump float lo = min(c.r, min(c.g, c.b));
                            mediump float hi = max(c.r, max(c.g, c.b));
                            bool grey = hi - lo < 0.16 * c.a;
                            bool slow = c.g - lo < cut * (c.r - lo);
                            gl_FragColor = (grey || slow) ? c * qt_Opacity : vec4(0.0);
                        }"
                }
            }
        }
    }

    // 3D: the route beyond the canvas, out to the view's reach, drawn at a
    // third of the size and enlarged (the perspective shrinks that distance
    // by more), with the canvas area left to the full-size line below.
    Canvas {
        id: routeFar
        readonly property real f: 3
        readonly property real side: Math.ceil(2 * tm._reach / f)
        visible: tm._reach > tm._canvas / 2 && tm.navigating && !tm.previewing && tm._routeCoords.length > 1
        width: side; height: side
        x: tm._canvas / 2 - tm._reach; y: tm._canvas / 2 - tm._reach
        transformOrigin: Item.TopLeft
        scale: f
        property real k: tm._originX + tm._originY + tm._routeCoords.length + tm._routeRev + side
        onKChanged: if (visible) requestPaint()
        property color tint: tm.routeColor
        onTintChanged: if (visible) requestPaint()
        onVisibleChanged: if (visible) requestPaint()
        onPaint: {
            var ctx = getContext("2d"); ctx.reset()
            if (!visible) return
            var c = tm._routeCoords, jams = tm._jams, off = tm._reach - tm._canvas / 2
            function px(i) { return (tm.screenX(c[i][0]) + off) / f }
            function py(i) { return (tm.screenY(c[i][1]) + off) / f }
            function trace(a, b) {
                ctx.beginPath()
                for (var i = a; i <= b; i++) { if (i === a) ctx.moveTo(px(i), py(i)); else ctx.lineTo(px(i), py(i)) }
                ctx.stroke()
            }
            ctx.lineJoin = "round"; ctx.lineCap = "round"
            ctx.strokeStyle = tm.routeCasingColor
            ctx.lineWidth = Math.max(9, tm._u * 0.028) / f; trace(0, c.length - 1)
            ctx.strokeStyle = tm.routeColor; ctx.lineWidth = Math.max(6, tm._u * 0.019) / f; trace(0, c.length - 1)
            for (var j = 0; j < jams.length; j++) {
                var a = Math.max(0, jams[j].a), b = Math.min(c.length - 1, jams[j].b)
                if (b <= a) continue
                ctx.strokeStyle = jams[j].mag === 3 ? "#e5392f" : (jams[j].mag === 1 ? "#f5b324" : "#f07f24")
                trace(a, b)
            }
            ctx.clearRect(off / f, off / f, tm._canvas / f, tm._canvas / f)
        }
    }

    // Route polyline (white casing + blue line), projected through the same
    // web-mercator transform as the tiles. Repaints as the map pans/zooms
    // (_originX/_originY change) or when a new route arrives.
    Canvas {
        id: routeCanvas
        anchors.fill: parent
        visible: tm.navigating && !tm.previewing && tm._routeCoords.length > 1
        property real k: tm._originX + tm._originY + tm._routeCoords.length + tm._routeRev
        onKChanged: requestPaint()
        property color tint: tm.routeColor
        onTintChanged: requestPaint()
        onVisibleChanged: requestPaint()
        function _trace(ctx) {
            ctx.beginPath()
            var c = tm._routeCoords
            for (var i = 0; i < c.length; i++) {
                var x = tm.screenX(c[i][0]), y = tm.screenY(c[i][1])
                if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
            }
        }
        onPaint: {
            var ctx = getContext("2d"); ctx.reset()
            if (!tm.navigating || tm._routeCoords.length < 2) return
            ctx.lineJoin = "round"; ctx.lineCap = "round"
            ctx.strokeStyle = tm.routeCasingColor
            ctx.lineWidth = Math.max(9, tm._u * 0.028); _trace(ctx); ctx.stroke()
            ctx.strokeStyle = tm.routeColor; ctx.lineWidth = Math.max(6, tm._u * 0.019); _trace(ctx); ctx.stroke()
            // The slow stretches, in the traffic colours: the line would
            // otherwise hide the traffic layer's own.
            var c = tm._routeCoords, jams = tm._jams
            for (var j = 0; j < jams.length; j++) {
                var a = Math.max(0, jams[j].a), b = Math.min(c.length - 1, jams[j].b)
                if (b <= a) continue
                ctx.strokeStyle = jams[j].mag === 3 ? "#e5392f" : (jams[j].mag === 1 ? "#f5b324" : "#f07f24")
                ctx.beginPath()
                for (var i = a; i <= b; i++) {
                    var x = tm.screenX(c[i][0]), y = tm.screenY(c[i][1])
                    if (i === a) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                }
                ctx.stroke()
            }
        }
    }

    // The routes of a preview: the others pale, the chosen one over them in
    // the route colour with its slow stretches.
    Canvas {
        id: previewCanvas
        anchors.fill: parent
        visible: tm.previewing && tm.previewRoutes.length > 0
        property real k: tm._originX + tm._originY + tm._previewGen + tm.previewRoutes.length * 16 + tm.previewSel
        onKChanged: requestPaint()
        property color tint: tm.routeColor
        onTintChanged: requestPaint()
        onVisibleChanged: requestPaint()
        onPaint: {
            var ctx = getContext("2d"); ctx.reset()
            var rs = tm.previewRoutes, sel = tm.previewSel
            if (!tm.previewing || !rs.length) return
            function trace(c, a, b) {
                ctx.beginPath()
                for (var i = a; i <= b; i++) {
                    var x = tm.screenX(c[i][0]), y = tm.screenY(c[i][1])
                    if (i === a) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                }
                ctx.stroke()
            }
            ctx.lineJoin = "round"; ctx.lineCap = "round"
            var wide = Math.max(9, tm._u * 0.028), thin = Math.max(6, tm._u * 0.019)
            for (var r = 0; r < rs.length; r++) {
                if (r === sel || rs[r].coords.length < 2) continue
                ctx.strokeStyle = tm.routeCasingColor; ctx.lineWidth = wide * 0.86
                trace(rs[r].coords, 0, rs[r].coords.length - 1)
                ctx.strokeStyle = tm.night ? "#7c8894" : "#93a0ad"; ctx.lineWidth = thin * 0.86
                trace(rs[r].coords, 0, rs[r].coords.length - 1)
            }
            if (sel >= rs.length || rs[sel].coords.length < 2) return
            var c = rs[sel].coords, jams = rs[sel].jams || []
            ctx.strokeStyle = tm.routeCasingColor; ctx.lineWidth = wide; trace(c, 0, c.length - 1)
            ctx.strokeStyle = tm.routeColor; ctx.lineWidth = thin; trace(c, 0, c.length - 1)
            for (var j = 0; j < jams.length; j++) {
                var a = Math.max(0, jams[j].a), b = Math.min(c.length - 1, jams[j].b)
                if (b <= a) continue
                ctx.strokeStyle = jams[j].mag === 3 ? "#e5392f" : (jams[j].mag === 1 ? "#f5b324" : "#f07f24")
                trace(c, a, b)
            }
        }
    }

    // Destination pin (flat map; tilted, the upright one below stands in).
    Rectangle {
        visible: tm.navigating && !tm.previewing && tm._destCoord !== null && tm._tiltDeg <= 0
        width: Math.max(18, tm._u * 0.045); height: width; radius: width / 2
        x: (tm._destCoord ? tm.screenX(tm._destCoord.longitude) : 0) - width / 2
        y: (tm._destCoord ? tm.screenY(tm._destCoord.latitude) : 0) - height
        color: "#ff3b30"; border.color: "white"; border.width: Math.max(2, width * 0.14)
    }
    } // tileLayer (translated for smooth panning)

    // Current-position marker: a heading arrow while moving (GPS course over
    // ground), a plain dot when stationary (no valid heading). At the canvas
    // centre (= the view's centre) while the map pans under the car; at the
    // car's place on the map once the view was moved away from it.
    Item {
        id: marker
        visible: tm._fix.latitudeValid && tm._fix.longitudeValid
        // Paler while its place is an estimate.
        opacity: tm.estimated ? 0.75 : 1
        Behavior on opacity { NumberAnimation { duration: 400 } }
        width: Math.max(26, tm._u * 0.075); height: width
        x: (tm.follow ? tm._canvas / 2 : tm.screenX(tm._carLon) + tileLayer.x) - width / 2
        y: (tm.follow ? tm._canvas / 2 : tm.screenY(tm._carLat) + tileLayer.y) - height / 2
        property bool hasHeading: tm._fix.directionValid

        // Rotating arrow (0° = north, clockwise), shown only with a heading.
        Item {
            anchors.fill: parent
            visible: marker.hasHeading
            rotation: tm._fix.direction
            Canvas {
                id: arrow
                anchors.fill: parent
                property color tint: tm.markerColor
                onTintChanged: requestPaint()
                onWidthChanged: requestPaint()
                onHeightChanged: requestPaint()
                onPaint: {
                    var ctx = getContext("2d"); ctx.reset();
                    var w = width, h = height, cx = w / 2;
                    ctx.beginPath();
                    ctx.moveTo(cx, h * 0.06);          // tip (points "up" = heading)
                    ctx.lineTo(w * 0.82, h * 0.92);    // right wing
                    ctx.lineTo(cx, h * 0.68);          // notch
                    ctx.lineTo(w * 0.18, h * 0.92);    // left wing
                    ctx.closePath();
                    ctx.fillStyle = tm.markerColor;
                    ctx.fill();
                    ctx.lineWidth = Math.max(2, w * 0.07);
                    ctx.lineJoin = "round";
                    ctx.strokeStyle = tm.markerEdgeColor;
                    ctx.stroke();
                }
            }
        }
        // Plain dot when GPS reports no heading (parked / standing still).
        Rectangle {
            anchors.centerIn: parent
            visible: !marker.hasHeading
            width: parent.width * 0.6; height: width; radius: width / 2
            color: tm.markerColor; border.color: tm.markerEdgeColor; border.width: Math.max(2, width * 0.14)
        }
    }
    } // mapContent (rotates with the map)

    // 3D: haze over the far distance, where the map ends.
    Rectangle {
        width: parent.width; height: Math.round(parent.height * 0.24)
        visible: tm._tiltDeg > 0
        opacity: tm._tiltMax > 0 ? Math.min(1, tm._tiltDeg / tm._tiltMax) : 0
        gradient: Gradient {
            GradientStop { position: 0.0; color: tm.night ? "#f00b0f14" : "#f0dfe8f0" }
            GradientStop { position: 0.45; color: tm.night ? "#900b0f14" : "#90dfe8f0" }
            GradientStop { position: 1.0; color: tm.night ? "#000b0f14" : "#00dfe8f0" }
        }
    }

    // 3D: the destination pin, upright on screen where its place on the
    // tilted map shows.
    Rectangle {
        id: tiltPin
        readonly property var at: {
            // everything that moves the map on screen
            var moved = mapContent.rotation + tm._tiltDeg + tileLayer.x + tileLayer.y + tm._originX
                      + tm._originY + mapContent.x + mapContent.y + tm.zoom
            if (!tm.navigating || tm.previewing || !tm._destCoord || tm._tiltDeg <= 0) return null
            var gx = tm.screenX(tm._destCoord.longitude), gy = tm.screenY(tm._destCoord.latitude)
            // How far behind the car it is on screen: near the eye, or
            // behind it, the perspective has no place for it.
            var r = mapContent.rotation * Math.PI / 180, c = tm._canvas / 2
            var dx = gx + tileLayer.x - c, dy = gy + tileLayer.y - c
            var behind = dx * Math.sin(r) + dy * Math.cos(r)
            if (behind * Math.sin(tm._tiltDeg * Math.PI / 180) > tm._eye * 0.7) return null
            return tileLayer.mapToItem(tm, gx, gy)
        }
        visible: at !== null
        width: Math.max(18, tm._u * 0.045); height: width; radius: width / 2
        x: (at ? at.x : 0) - width / 2
        y: (at ? at.y : 0) - height
        color: "#ff3b30"; border.color: "white"; border.width: Math.max(2, width * 0.14)
    }

    // The place a preview leads to, and the place picked by a long press:
    // upright on screen at their spot on the map, flat or tilted.
    MapPin {
        map: tm; tiles: tileLayer; turned: mapContent
        coord: tm.previewDest
        color: "#ff3b30"
    }
    MapPin {
        map: tm; tiles: tileLayer; turned: mapContent
        coord: tm.pin ? tm.pin.coord : null
        color: tm.markerColor
        ring: true
    }

    // The tile provider's credit line (required by every tile usage policy).
    // CarMain moves it clear of its cards.
    property real creditRightMargin: cornerRadius
    property real creditVMargin: 0
    property bool creditAtTop: false
    Rectangle {
        anchors.right: parent.right
        anchors.rightMargin: tm.creditRightMargin
        y: tm.creditAtTop ? tm.creditVMargin : tm.height - height - tm.creditVMargin
        radius: tm.creditAtTop ? height / 2 : 0
        width: credit.width + 10; height: credit.height + 4
        color: tm.night ? "#99000000" : "#99ffffff"
        Text {
            id: credit; anchors.centerIn: parent
            text: tm.attribution
            color: tm.night ? "#cfe0f0" : "#334"
            font.pixelSize: Math.max(10, tm._u * 0.022)
        }
        Binding { target: credit; property: "font.family"; value: tm.fontFamily; when: tm.fontFamily !== "" }
    }

    PositionSource {
        id: gps
        active: tm.positionSource !== "car"
        updateInterval: 1000
        onSourceErrorChanged: tm.mlog("GPS sourceError=" + sourceError + " (0=none,2=closed,...)")
        onActiveChanged: tm.mlog("GPS active=" + active + " valid=" + valid)
        onPositionChanged: tm._gotPhoneFix(position)
    }
}
