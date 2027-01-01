import QtQuick 2.6
import Sailfish.Silica 1.0

// The navigation rail: a panel docked at one edge of the screen (car.railSide:
// the driver's side, along the bottom on a tall screen, or where the car
// Settings put it) with the time and the phone's signal and battery, the main apps, then the app launcher and
// settings at the far end. The open app is marked the Silica way: its icon in
// the highlight colour over a wash, with a glowing bar at the screen edge.
Item {
    id: rail
    property var car
    readonly property string side: rail.car ? rail.car.railSide : "left"
    readonly property bool vertical: rail.side === "left" || rail.side === "right"
    // The screen edge is at the rail's far end across it (right or bottom).
    readonly property bool edgeFar: rail.side === "right" || rail.side === "bottom"
    // Across the screen the order starts at the driver's side.
    readonly property bool mirrored: rail.car ? rail.car.rhd : false

    readonly property var mainApps: [
        { key: "maps", icon: "image://theme/icon-m-location" },
        { key: "media", icon: "image://theme/icon-m-media-songs" },
        { key: "phone", icon: "image://theme/icon-m-call" },
        { key: "games", icon: "image://theme/icon-m-game-controller" }
    ]
    readonly property var endApps: [
        { key: "apps", icon: "image://theme/icon-m-add-to-grid" },
        { key: "settings", icon: "image://theme/icon-m-setting" }
    ]
    readonly property int count: mainApps.length + endApps.length
    // The clock's share of the rail (with the phone's status under it), then
    // equal cells for the buttons.
    readonly property real clockL: vertical ? Theme.itemSizeSmall + (phoneStatusRow.visible ? phoneStatusRow.height : 0)
                                            : Math.max(Theme.itemSizeLarge, phoneStatusRow.visible ? phoneStatusRow.width + 2 * Theme.paddingMedium : 0)
    readonly property real cell: Math.floor(Math.min(vertical ? Theme.itemSizeSmall + Theme.paddingSmall
                                                              : Theme.itemSizeMedium,
                                                     ((vertical ? height : width) - clockL) / (count + 0.3)))

    Rectangle {
        anchors.fill: parent
        color: rail.car ? rail.car.glassDocked : "black"
    }
    // A hairline where the rail meets the map or a pane.
    Rectangle {
        color: rail.car ? rail.car.hairline : "transparent"
        x: rail.vertical && !rail.edgeFar ? parent.width - width : 0
        y: !rail.vertical && !rail.edgeFar ? parent.height - height : 0
        width: rail.vertical ? Math.max(1, Math.round(Theme.pixelRatio)) : parent.width
        height: rail.vertical ? parent.height : Math.max(1, Math.round(Theme.pixelRatio))
    }

    // The time (the head unit often has its own, but it may be hidden).
    Label {
        id: clock
        property date now: new Date()
        Timer { interval: 10000; running: true; repeat: true; onTriggered: clock.now = new Date() }
        x: rail.vertical ? (parent.width - width) / 2
                         : (rail.mirrored ? parent.width - rail.clockL : 0) + (rail.clockL - width) / 2
        y: ((rail.vertical ? rail.clockL : parent.height)
            - height - (phoneStatusRow.visible ? phoneStatusRow.height : 0)) / 2
        font.pixelSize: Theme.fontSizeMedium
        text: Qt.formatTime(now, "H:mm")
    }
    PhoneStatusRow {
        id: phoneStatusRow
        car: rail.car
        narrow: rail.vertical
        anchors { horizontalCenter: clock.horizontalCenter; top: clock.bottom }
    }

    Component {
        id: railButton
        BackgroundItem {
            id: rb
            property string key: ""
            objectName: "rail-" + key
            property string source: ""
            readonly property bool active: !!rail.car && rail.car.activeApp === key
            width: rail.vertical ? rail.width : rail.cell
            height: rail.vertical ? rail.cell : rail.height
            _screenMargin: 0
            onClicked: rail.car.openApp(key)

            // The wash fades away from the screen edge.
            Rectangle {
                visible: rb.active
                anchors.centerIn: parent
                width: rail.vertical ? parent.height : parent.width
                height: rail.vertical ? parent.width : parent.height
                rotation: rail.vertical ? (rail.edgeFar ? -90 : 90) : (rail.edgeFar ? 0 : 180)
                gradient: Gradient {
                    GradientStop { position: 0.0; color: Theme.rgba(rail.car.pal.highlightBackgroundColor, 0.0) }
                    GradientStop { position: 1.0; color: Theme.rgba(rail.car.pal.highlightBackgroundColor, 0.4) }
                }
            }
            // The glowing bar at the screen edge.
            Rectangle {
                visible: rb.active
                color: rail.car.hl
                width: rail.vertical ? Theme.paddingSmall : parent.width * 0.5
                height: rail.vertical ? parent.height * 0.5 : Theme.paddingSmall
                radius: Math.min(width, height) / 2
                x: rail.vertical ? (rail.edgeFar ? parent.width - width : 0) : (parent.width - width) / 2
                y: rail.vertical ? (parent.height - height) / 2 : (rail.edgeFar ? parent.height - height : 0)
            }
            Icon {
                anchors.centerIn: parent
                width: Theme.iconSizeMedium * 0.85; height: width
                source: rb.source
                highlighted: rb.active || rb.highlighted
            }
        }
    }

    // Main apps after the clock; on a rail across the screen with right-hand
    // drive the order runs from the driver's side too.
    Repeater {
        model: rail.mainApps
        Loader {
            sourceComponent: railButton
            x: rail.vertical ? 0
                             : (rail.mirrored ? rail.width - rail.clockL - (index + 1) * rail.cell
                                              : rail.clockL + index * rail.cell)
            y: rail.vertical ? rail.clockL + index * rail.cell : 0
            onLoaded: { item.key = modelData.key; item.source = modelData.icon }
        }
    }
    Repeater {
        model: rail.endApps
        Loader {
            sourceComponent: railButton
            x: rail.vertical ? 0
                             : (rail.mirrored ? (rail.endApps.length - 1 - index) * rail.cell
                                              : rail.width - (rail.endApps.length - index) * rail.cell)
            y: rail.vertical ? rail.height - (rail.endApps.length - index) * rail.cell : 0
            onLoaded: { item.key = modelData.key; item.source = modelData.icon }
        }
    }
}
