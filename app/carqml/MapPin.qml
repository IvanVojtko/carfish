import QtQuick 2.6

// A pin on the map (TileMap): upright on screen, its foot at a coordinate,
// wherever the map's rotation and tilt put that spot.
// map: the TileMap; tiles: its tile layer (the frame coordinates are
// projected in); turned: the item that rotates and tilts.
Item {
    id: pin
    property var map
    property Item tiles
    property Item turned
    property var coord: null            // a coordinate, null = no pin
    property color color: "#ff3b30"
    // A ring in the colour around a white middle, not a filled dot.
    property bool ring: false

    readonly property var at: {
        // everything that moves the map on screen
        var moved = turned.rotation + map._tiltDeg + tiles.x + tiles.y + map._originX + map._originY
                  + turned.x + turned.y + map.zoom
        if (!pin.coord) return null
        var gx = map.screenX(pin.coord.longitude), gy = map.screenY(pin.coord.latitude)
        if (map._tiltDeg > 0) {
            // Near the eye of the tilted view, or behind it, there is no
            // place on screen for it.
            var r = turned.rotation * Math.PI / 180, c = map._canvas / 2
            var dx = gx + tiles.x - c, dy = gy + tiles.y - c
            var behind = dx * Math.sin(r) + dy * Math.cos(r)
            if (behind * Math.sin(map._tiltDeg * Math.PI / 180) > map._eye * 0.7) return null
        }
        return tiles.mapToItem(map, gx, gy)
    }
    visible: at !== null
    width: Math.max(20, map._u * 0.05); height: width
    x: (at ? at.x : 0) - width / 2
    y: (at ? at.y : 0) - height - stem.height * 0.6

    Rectangle {   // the stem down to the spot
        id: stem
        anchors.horizontalCenter: parent.horizontalCenter
        y: parent.height - radius
        width: Math.max(3, parent.width * 0.16); height: parent.height * 0.5
        radius: width / 2
        color: pin.ring ? pin.color : "white"
    }
    Rectangle {
        anchors.fill: parent
        radius: width / 2
        color: pin.ring ? "white" : pin.color
        border.color: pin.ring ? pin.color : "white"
        border.width: Math.max(2, width * (pin.ring ? 0.24 : 0.14))
    }
}
