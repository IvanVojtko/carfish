import QtQuick 2.0
import Sailfish.Silica 1.0

// A destination for the car, typed on the phone: search (OpenStreetMap), or
// one of the car map's saved places. The place goes to the car screen, which
// shows the routes there and starts one. With no car connected it waits for
// the next one (two hours at most).
Page {
    id: page
    // A search to start with (a geo: link that only named a place).
    property string initialQuery: ""

    property string query: ""         // what the search field holds
    property var results: []          // [{title, sub, label, lat, lon, dist}]
    property bool busy: false
    property bool failed: false
    property int gen: 0
    readonly property var sent: controller.sentDestination
    readonly property bool waiting: sent.label !== undefined

    // A label's first part as the title, the next two as the detail line.
    function split(label) {
        var p = String(label || "").split(",").map(function(x) { return x.trim() })
        var n = /^[0-9]/.test(p[0]) && p.length > 1 ? 2 : 1
        return { title: p.slice(0, n).join(", "), sub: p.slice(n, n + 2).join(", ") }
    }
    function metres(lat1, lon1, lat2, lon2) {
        var k = Math.cos(lat1 * Math.PI / 180), dx = (lon2 - lon1) * k, dy = lat2 - lat1
        return Math.sqrt(dx * dx + dy * dy) * 111320
    }
    function fmtDist(m) {
        if (m >= 1000) return (m / 1000).toFixed(m < 10000 ? 1 : 0) + " km"
        return Math.round(m / 10) * 10 + " m"
    }
    // A short title and a "street number, town" line for a Nominatim hit
    // (the car's search names them the same way).
    function names(r) {
        var a = r.address || {}
        var street = a.road || a.pedestrian || a.square || a.footway || ""
        var hn = a.house_number || ""
        if (street && hn) street += " " + hn
        var town = a.city || a.town || a.village || a.municipality || a.hamlet || ""
        var title = r.name || street || hn || (r.display_name || "").split(",")[0]
        var parts = []
        if (street && street !== title) parts.push(street)
        if (town && town !== title) parts.push(town)
        if (!parts.length) {
            var reg = a.state || a.county || ""
            if (reg && reg !== title) parts.push(reg)
        }
        if (a.country && !parts.length) parts.push(a.country)
        var sub = parts.join(", ")
        return { title: title, sub: sub, label: sub ? title + ", " + sub : title }
    }
    function get(url, cb) {
        var xhr = new XMLHttpRequest()
        xhr.onreadystatechange = function() {
            if (xhr.readyState !== XMLHttpRequest.DONE) return
            var data = null
            if (xhr.status === 200) { try { data = JSON.parse(xhr.responseText) } catch (e) { data = null } }
            cb(data)
        }
        xhr.open("GET", url); xhr.send()
    }
    // Near where the car map last was first (a bounded search, which finds
    // the local shop a worldwide ranking would bury), then everywhere.
    function search(text) {
        var g = ++page.gen
        text = text.trim()
        if (text.length < 2) { page.results = []; page.busy = false; page.failed = false; return }
        page.busy = true; page.failed = false
        var here = controller.mapPosition()
        var known = here.lat !== undefined
        var base = "https://nominatim.openstreetmap.org/search?format=jsonv2&limit=10&addressdetails=1&q="
                 + encodeURIComponent(text)
        function rows(arr) {
            var out = []
            for (var i = 0; arr && i < arr.length; i++) {
                var nm = page.names(arr[i]), lat = parseFloat(arr[i].lat), lon = parseFloat(arr[i].lon)
                out.push({ title: nm.title, sub: nm.sub, label: nm.label, lat: lat, lon: lon,
                           key: arr[i].osm_type + arr[i].osm_id,
                           dist: known ? page.metres(here.lat, here.lon, lat, lon) : -1 })
            }
            return out
        }
        function wide(local) {
            page.get(base, function(arr) {
                if (g !== page.gen) return
                page.busy = false
                if (!arr && !local.length) { page.failed = true; return }
                var seen = {}, out = local.slice()
                for (var i = 0; i < out.length; i++) seen[out[i].key] = true
                var more = rows(arr).filter(function(r) { return !seen[r.key] })
                if (known) more.sort(function(a, b) { return a.dist - b.dist })
                page.results = out.concat(more)
            })
        }
        if (!known) { wide([]); return }
        var d = 0.3
        var box = (here.lon - d) + "," + (here.lat + d) + "," + (here.lon + d) + "," + (here.lat - d)
        page.get(base + "&bounded=1&viewbox=" + box, function(arr) {
            if (g !== page.gen) return
            var local = rows(arr).sort(function(a, b) { return a.dist - b.dist })
            page.results = local
            // OpenStreetMap's search allows one request a second
            wideTimer.local = local
            wideTimer.wanted = g
            wideTimer.widen = wide
            wideTimer.restart()
        })
    }
    Timer {
        id: wideTimer
        interval: 1100
        property var local: []
        property int wanted: 0
        property var widen
        onTriggered: if (wanted === page.gen && widen) widen(local)
    }
    Timer { id: typing; interval: 700; onTriggered: page.search(page.query) }

    function send(label, lat, lon) {
        controller.sendDestination(label, lat, lon)
        Notices.show(controller.running ? qsTr("Sent to the car screen") : qsTr("Kept for the car"),
                     Notice.Short, Notice.Center)
        pageStack.pop()
    }

    // What the list shows: the saved places until something is typed.
    readonly property var saved: {
        var out = [], pl = controller.places, rec = controller.recentPlaces
        if (pl.home) out.push({ icon: "icon-m-home", title: qsTr("Home"), sub: pl.home.label, place: pl.home })
        if (pl.work) out.push({ icon: "icon-m-company", title: qsTr("Work"), sub: pl.work.label, place: pl.work })
        for (var i = 0; i < rec.length; i++) {
            var s = page.split(rec[i].label)
            out.push({ icon: "icon-m-history", title: s.title, sub: s.sub, place: rec[i] })
        }
        return out
    }
    readonly property bool typed: page.query.trim().length >= 2

    SilicaListView {
        id: list
        anchors.fill: parent
        currentIndex: -1      // or the search field loses the keyboard when the list changes
        header: Column {
            width: list.width
            PageHeader {
                title: qsTr("Destination")
                description: controller.running ? qsTr("Goes to the car screen")
                                                : qsTr("Kept for the car, until it connects")
            }
            // the one on its way
            ListItem {
                visible: page.waiting
                contentHeight: Theme.itemSizeMedium
                onClicked: openMenu()
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("Don't send it")
                        onClicked: controller.clearSentDestination()
                    }
                }
                Icon {
                    id: sentIcon
                    x: Theme.horizontalPageMargin
                    anchors.verticalCenter: parent.verticalCenter
                    source: "image://theme/icon-m-car"
                    highlighted: true
                }
                Column {
                    anchors { left: sentIcon.right; leftMargin: Theme.paddingMedium
                              right: parent.right; rightMargin: Theme.horizontalPageMargin
                              verticalCenter: parent.verticalCenter }
                    Label {
                        width: parent.width
                        truncationMode: TruncationMode.Fade
                        color: Theme.highlightColor
                        text: page.waiting ? page.split(page.sent.label).title : ""
                    }
                    Label {
                        width: parent.width
                        truncationMode: TruncationMode.Fade
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.secondaryHighlightColor
                        text: controller.running ? qsTr("Waiting for the car screen")
                                                 : qsTr("Opens on the car screen when a car connects")
                    }
                }
            }
            SearchField {
                id: searchField
                width: parent.width
                placeholderText: qsTr("Search for a place or an address")
                inputMethodHints: Qt.ImhNoPredictiveText
                EnterKey.iconSource: "image://theme/icon-m-enter-accept"
                EnterKey.onClicked: { typing.stop(); page.search(text); focus = false }
                onTextChanged: { page.query = text; typing.restart() }
                Component.onCompleted: if (page.initialQuery !== "") text = page.initialQuery
            }
        }
        model: page.typed ? page.results : page.saved
        delegate: ListItem {
            id: item
            contentHeight: Theme.itemSizeMedium
            onClicked: {
                if (page.typed) page.send(modelData.label, modelData.lat, modelData.lon)
                else page.send(modelData.place.label, modelData.place.lat, modelData.place.lon)
            }
            Icon {
                id: rowIcon
                x: Theme.horizontalPageMargin
                anchors.verticalCenter: parent.verticalCenter
                source: "image://theme/" + (page.typed ? "icon-m-location" : modelData.icon)
                highlighted: item.highlighted
            }
            Column {
                anchors { left: rowIcon.right; leftMargin: Theme.paddingMedium
                          right: distLabel.left; rightMargin: Theme.paddingMedium
                          verticalCenter: parent.verticalCenter }
                Label {
                    width: parent.width
                    truncationMode: TruncationMode.Fade
                    color: item.highlighted ? Theme.highlightColor : Theme.primaryColor
                    text: modelData.title
                }
                Label {
                    width: parent.width
                    visible: text.length > 0
                    truncationMode: TruncationMode.Fade
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: item.highlighted ? Theme.secondaryHighlightColor : Theme.secondaryColor
                    text: modelData.sub
                }
            }
            Label {
                id: distLabel
                anchors { right: parent.right; rightMargin: Theme.horizontalPageMargin
                          verticalCenter: parent.verticalCenter }
                font.pixelSize: Theme.fontSizeSmall
                color: Theme.secondaryColor
                text: page.typed && modelData.dist >= 0 ? page.fmtDist(modelData.dist) : ""
            }
        }
        ViewPlaceholder {
            enabled: list.count === 0 && !page.waiting
            text: !page.typed ? qsTr("No saved places yet")
                  : page.busy ? qsTr("Searching…")
                  : page.failed ? qsTr("The search got no answer")
                  : qsTr("Nothing found")
            hintText: !page.typed ? qsTr("Search above. Home, Work and recent destinations from the car screen show up here.")
                      : page.failed ? qsTr("Check the phone's connection.") : ""
        }
        VerticalScrollDecorator {}
    }
}
