import QtQuick 2.6
import Sailfish.Silica 1.0

// A round glass button over the map, holding one theme icon.
MouseArea {
    id: btn
    property var car
    property alias icon: image
    // Switched on (the traffic layer): the icon takes the highlight colour.
    property bool active: false
    readonly property bool down: pressed && containsMouse
    width: Theme.itemSizeExtraSmall; height: width

    Rectangle {
        anchors.fill: parent
        radius: width / 2
        color: !btn.car ? "transparent" : (btn.down ? Qt.tint(btn.car.glass, btn.car.wash) : btn.car.glass)
        border.width: btn.car ? btn.car.edgeW : 0
        border.color: btn.car ? btn.car.glassEdge : "transparent"
    }
    Icon {
        id: image
        anchors.centerIn: parent
        width: Theme.iconSizeSmallPlus; height: width
        highlighted: btn.down || btn.active
    }
}
