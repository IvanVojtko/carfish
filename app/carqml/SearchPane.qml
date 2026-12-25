import QtQuick 2.6
import Sailfish.Silica 1.0

// Destination search: the query line, saved places or results, and the
// on-screen keyboard (usable while moving, so a passenger can enter a
// destination). Also lists charging or petrol stations (car.nearby) and picks
// the Home / Work places (car.pickPlace).
CarPane {
    id: pane
    objectName: "SearchPane"
    headerVisible: false

    readonly property var map: pane.car ? pane.car.navMap : null
    readonly property real queryH: Theme.itemSizeSmall + Theme.paddingMedium
    readonly property real rowH: Theme.itemSizeSmall + Theme.paddingSmall
    // The keyboard stays tucked away while the saved-places list is showing
    // (so the whole list fits); tapping the query line brings it up.
    property bool kbForced: false
    // Put away again to see the whole list of results: by the Search key or
    // by moving the list. Tapping the query line brings it back.
    property bool kbHidden: false
    // Wide and low (a dashboard strip): the keyboard keeps to the driver's
    // side, the list has the rest, and both stay up.
    readonly property bool beside: width >= Theme.itemSizeHuge * 7 && height < Theme.itemSizeSmall * 10
    readonly property bool mirrored: !!pane.car && pane.car.rhd
    readonly property bool kbShown: pane.car.nearby === ""
                                    && (beside || (!kbHidden && (kbForced || pane.car.searchText.length > 0
                                                                 || pane.car.pickPlace !== "" || !pane.car.havePlaces)))
    // The list beside the keyboard, or above it.
    readonly property real listX: beside && kbShown && !mirrored ? keyboard.width : 0
    readonly property real listW: width - (beside && kbShown ? keyboard.width : 0)
    readonly property real listH: height - queryRow.height - (kbShown && !beside ? keyboard.height : 0)
    onVisibleChanged: if (!visible) { kbForced = false; kbHidden = false }
    Connections {
        target: pane.car
        // nothing typed: nothing to see more of, and the keyboard is needed
        onSearchTextChanged: if (pane.car.searchText === "") pane.kbHidden = false
    }

    // debounce live geocoding as the user types
    Timer {
        id: searchDebounce; interval: 450
        onTriggered: if (pane.map) pane.map.search(pane.car.searchText)
    }
    function typeChar(c) { pane.car.searchText += c; searchDebounce.restart() }
    function backspace() { pane.car.searchText = pane.car.searchText.slice(0, -1); searchDebounce.restart() }
    function runSearch() { searchDebounce.stop(); if (pane.map) pane.map.search(pane.car.searchText) }

    // --- query line + cancel ---
    Item {
        id: queryRow
        width: parent.width; height: pane.queryH
        BackgroundItem {
            objectName: "searchQuery"
            anchors { left: parent.left; right: cancelBtn.left; rightMargin: Theme.paddingLarge }
            height: parent.height
            _screenMargin: 0
            enabled: pane.car.nearby === ""
            onClicked: { pane.kbForced = true; pane.kbHidden = false }
            Icon {
                id: queryIcon
                x: Theme.horizontalPageMargin
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.iconSizeMedium * 0.8; height: width
                source: pane.car.nearby ? pane.car.stationIcon(pane.car.nearby) : "image://theme/icon-m-search"
                highlighted: true
            }
            Label {
                id: queryText
                anchors { left: queryIcon.right; leftMargin: Theme.paddingMedium
                          verticalCenter: parent.verticalCenter }
                width: Math.min(implicitWidth, parent.width - x - Theme.paddingLarge)
                // a long query keeps its end (where the typing is) in view;
                // a hint that doesn't fit fades out at its end
                horizontalAlignment: pane.car.searchText.length > 0 && implicitWidth > width ? Text.AlignRight
                                                                                             : Text.AlignLeft
                truncationMode: TruncationMode.Fade
                readonly property bool typed: pane.car.searchText.length > 0 || pane.car.nearby !== ""
                color: typed ? palette.primaryColor : palette.secondaryColor
                font.pixelSize: Theme.fontSizeLarge
                font.family: Theme.fontFamilyHeading
                text: pane.car.nearby ? pane.car.stationText[pane.car.nearby].title
                      : pane.car.searchText.length ? pane.car.searchText
                      : pane.car.pickPlace === "home" ? "Search for your home address"
                      : pane.car.pickPlace === "work" ? "Search for your work address"
                      : pane.kbShown ? "Type a destination" : "Where to?"
            }
            // the text cursor, while the keyboard is up
            Rectangle {
                visible: pane.kbShown
                x: pane.car.searchText.length ? queryText.x + queryText.width + Theme.paddingSmall / 2
                                              : queryText.x - Theme.paddingSmall
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(2, Math.round(Theme.paddingSmall / 2)); height: Theme.fontSizeLarge
                color: pane.car.hl
            }
        }
        Button {
            id: cancelBtn
            objectName: "searchCancel"
            anchors { right: parent.right; rightMargin: Theme.horizontalPageMargin
                      verticalCenter: parent.verticalCenter }
            preferredWidth: Theme.buttonWidthExtraSmall
            text: "Cancel"
            onClicked: {
                pane.car.searchText = ""
                if (pane.car.pickPlace) pane.car.pickPlace = ""   // back to the places list
                else if (pane.car.nearby) pane.car.nearby = ""
                else pane.car.searching = false
            }
        }
        // the field's underline
        Rectangle {
            x: Theme.horizontalPageMargin; width: parent.width - x * 2
            y: parent.height - height
            height: Math.max(1, Math.round(Theme.pixelRatio * 1.5))
            color: Theme.rgba(pane.car.pal.highlightColor, Theme.opacityLow)
        }
    }

    // One row of either list: an icon, a title over a detail line, and a
    // trailing note (the distance).
    Component {
        id: placeRow
        BackgroundItem {
            id: row
            property string iconSource: ""
            property bool iconHighlighted: false
            property string title: ""
            property string sub: ""
            property string note: ""
            property bool strong: true      // false: the title in the secondary colour
            width: parent ? parent.width : 0
            height: pane.rowH
            _screenMargin: 0
            Icon {
                id: rowIcon
                visible: row.iconSource !== ""
                x: Theme.horizontalPageMargin
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.iconSizeSmallPlus; height: width
                source: row.iconSource
                highlighted: row.iconHighlighted || row.highlighted
                color: palette.secondaryColor
            }
            Column {
                anchors { left: parent.left; right: noteLabel.left; verticalCenter: parent.verticalCenter
                          leftMargin: Theme.horizontalPageMargin + Theme.iconSizeSmallPlus + Theme.paddingLarge
                          rightMargin: Theme.paddingLarge }
                Label {
                    width: parent.width
                    truncationMode: TruncationMode.Fade
                    color: row.highlighted ? palette.highlightColor
                                           : (row.strong ? palette.primaryColor : palette.secondaryColor)
                    text: row.title
                }
                Label {
                    width: parent.width
                    visible: text.length > 0
                    truncationMode: TruncationMode.Fade
                    color: row.highlighted ? palette.secondaryHighlightColor : palette.secondaryColor
                    font.pixelSize: Theme.fontSizeExtraSmall
                    text: row.sub
                }
            }
            Label {
                id: noteLabel
                anchors { right: parent.right; rightMargin: Theme.horizontalPageMargin
                          verticalCenter: parent.verticalCenter }
                color: palette.secondaryColor
                font.pixelSize: Theme.fontSizeSmall
                text: row.note
            }
        }
    }

    // --- saved places (shown until the user types): Home, Work, recents ---
    SilicaListView {
        id: placesList
        visible: pane.car.havePlaces && pane.car.searchText.length < 2 && !pane.car.pickPlace && !pane.car.nearby
        x: pane.listX; y: queryRow.height; width: pane.listW; height: pane.listH
        clip: true
        model: {
            if (!pane.car.havePlaces) return []
            var pl = carScreen.places, out = []
            out.push({ kind: "home", icon: "icon-m-home", title: "Home", place: pl.home || null })
            out.push({ kind: "work", icon: "icon-m-company", title: "Work", place: pl.work || null })
            // What the car runs on; both when it may take either.
            var kinds = pane.car.stationKind === "charging" ? ["charging"]
                      : pane.car.mayCharge ? ["fuel", "charging"] : ["fuel"]
            for (var k = 0; k < kinds.length; k++)
                out.push({ kind: "stations", stations: kinds[k], title: pane.car.stationText[kinds[k]].title, place: null })
            var rec = carScreen.recentPlaces || []
            for (var i = 0; i < rec.length; i++)
                out.push({ kind: "recent", icon: "icon-m-history", index: i, place: rec[i],
                           title: pane.car.splitLabel(rec[i].label).title })
            return out
        }
        delegate: Loader {
            width: placesList.width
            sourceComponent: placeRow
            readonly property bool saved: modelData.place !== null
            onLoaded: {
                item.iconSource = modelData.kind === "stations" ? pane.car.stationIcon(modelData.stations)
                                : "image://theme/" + modelData.icon
                item.iconHighlighted = modelData.kind !== "recent"
                item.title = modelData.title
                item.strong = modelData.kind === "recent" || modelData.kind === "stations" || saved
                item.sub = modelData.kind === "recent" ? pane.car.splitLabel(modelData.place.label).sub
                         : modelData.kind === "stations" ? "From OpenStreetMap, within 25 km"
                         : (saved ? modelData.place.label : "Tap to set")
                item.clicked.connect(function() {
                    if (modelData.kind === "stations") pane.car.openStations(modelData.stations)
                    else if (saved) pane.car.goToPlace(modelData.place, modelData.kind === "recent")
                    else pane.car.pickPlace = modelData.kind     // Home/Work not set yet: pick it
                })
                // Hold: change Home/Work, or forget a recent destination.
                item.pressAndHold.connect(function() {
                    if (modelData.kind === "stations") return
                    if (modelData.kind === "recent") carScreen.removeRecentPlace(modelData.index)
                    else pane.car.pickPlace = modelData.kind
                })
            }
        }
        VerticalScrollDecorator {}
    }

    // --- results ---
    SilicaListView {
        id: results
        visible: !placesList.visible
        x: pane.listX; y: queryRow.height; width: pane.listW; height: pane.listH
        clip: true
        onMovementStarted: if (pane.car.searchText.length > 0) pane.kbHidden = true
        model: {
            if (!pane.map) return null
            if (pane.car.nearby) return pane.map.stationModel
            var saved = pane.car.savedMatches(pane.car.searchText)
            // Drop online hits that are one of the saved places shown above.
            var online = pane.map.geocodeModel.filter(function(r) {
                for (var i = 0; i < saved.length; i++)
                    if (saved[i].address.text === r.address.text
                            || saved[i].coordinate.distanceTo(r.coordinate) < 60) return false
                return true
            })
            return saved.concat(online)
        }
        delegate: Loader {
            width: results.width
            sourceComponent: placeRow
            onLoaded: {
                // Saved places (Home/Work/recent) carry their icon, as in the places list.
                var kind = modelData._kind
                item.iconSource = pane.car.nearby ? pane.car.stationIcon(pane.car.nearby)
                                : "image://theme/" + (kind === "home" ? "icon-m-home"
                                  : kind === "work" ? "icon-m-company"
                                  : kind === "recent" ? "icon-m-history" : "icon-m-location")
                item.iconHighlighted = kind === "home" || kind === "work"
                item.title = modelData.title || modelData.address.text
                // "street, town" for places; power/points/operator for chargers,
                // brand/hours/street for petrol stations.
                item.sub = modelData.sub || ""
                // Distance from here (results are sorted nearest-first).
                item.note = (pane.map && modelData._dist !== undefined) ? pane.map._fmtDist(modelData._dist) : ""
                item.clicked.connect(function() {
                    var c = modelData.coordinate, label = modelData.address.text
                    if (pane.car.pickPlace && pane.car.havePlaces) {
                        // Choosing Home/Work: save it and go back to the places list.
                        carScreen.setPlace(pane.car.pickPlace, label, c.latitude, c.longitude)
                        pane.car.pickPlace = ""; pane.car.searchText = ""
                        return
                    }
                    if (modelData._kind) {   // a saved place listed above the online hits
                        pane.car.goToPlace(modelData._place, modelData._kind === "recent")
                        return
                    }
                    // A station picked during a trip becomes a stop, driven
                    // at once: the original destination is offered again
                    // after it. Everything else shows its routes first.
                    if (pane.car.nearby && pane.car.navigating) {
                        if (pane.map) pane.map.navigateVia(c, label, pane.car.nearby)
                        pane.car.searching = false; pane.car.searchText = ""
                    } else {
                        pane.car.previewPlace(c, label, !pane.car.nearby)
                    }
                })
            }
        }
        InfoLabel {
            anchors.verticalCenter: parent.verticalCenter
            visible: results.count === 0 && (pane.car.nearby !== "" || pane.car.searchText.length >= 2)
            font.pixelSize: Theme.fontSizeLarge
            text: pane.car.nearby
                  ? (pane.map && pane.map.stationSearching ? pane.car.stationText[pane.car.nearby].busy
                                                           : pane.car.stationText[pane.car.nearby].none)
                  : (pane.map && pane.map.searching) ? "Searching…" : "No results"
        }
        VerticalScrollDecorator {}
    }

    // --- on-screen keyboard ---
    CarKeyboard {
        id: keyboard
        car: pane.car
        visible: pane.kbShown
        x: pane.beside && pane.mirrored ? pane.width - width : 0
        width: pane.beside ? Math.min(Math.round(pane.width * 0.56), Theme.itemSizeSmall * 10) : pane.width
        height: pane.beside ? pane.height - queryRow.height
                            : Math.round(Math.min(pane.height * 0.5, Theme.itemSizeSmall * 4.4))
        y: pane.height - height
        actionText: "Search"
        onTyped: pane.typeChar(ch)
        onBackspace: pane.backspace()
        onAccepted: { pane.runSearch(); if (pane.car.searchText.length > 0) pane.kbHidden = true }
    }
}
