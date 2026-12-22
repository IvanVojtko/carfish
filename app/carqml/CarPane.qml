import QtQuick 2.6
import Sailfish.Silica 1.0

// A pane that fills the area beside the rail: the ambience-tinted background
// and a Silica page header. Its children go under the header.
Item {
    id: pane
    property var car
    property alias title: header.title
    property alias description: header.description
    // The header's free part, left of the title (tabs, a Close button).
    property alias headerContent: header.extraContent
    // false: no header, the content gets the whole pane (the search pane).
    property bool headerVisible: true
    default property alias content: body.data

    // The scheme's background with a wash of the ambience colour, like a
    // Silica page without its wallpaper. Opaque: the map under it is hidden.
    Rectangle {
        id: wash
        anchors.fill: parent
        // (a light background takes far less of it than a dark one)
        readonly property real tint: !pane.car ? 0 : (pane.car.night ? 0.16 : 0.07)
        gradient: Gradient {
            GradientStop { position: 0.0; color: pane.car ? Qt.tint(pane.car.pal.overlayBackgroundColor,
                                                                    Theme.rgba(pane.car.pal.highlightBackgroundColor, wash.tint)) : "black" }
            GradientStop { position: 1.0; color: pane.car ? Qt.tint(pane.car.pal.overlayBackgroundColor,
                                                                    Theme.rgba(pane.car.pal.highlightBackgroundColor, wash.tint * 0.3)) : "black" }
        }
    }
    // Taps on empty parts go nowhere (not to what lies under the pane).
    MouseArea { anchors.fill: parent }

    PageHeader {
        id: header
        // No Page here: a compact header, as on a landscape page.
        visible: pane.headerVisible
        height: Math.max(Theme.itemSizeSmall, implicitHeight)
        topMargin: Theme.paddingMedium
    }
    Item {
        id: body
        // (not anchored to the bottom as well: with the y below that held
        // only while the pane never changed its height, and a call's bar
        // changes it)
        width: parent.width
        y: pane.headerVisible ? header.height : 0
        height: parent.height - y
    }
}
