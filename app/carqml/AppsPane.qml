import QtQuick 2.6
import Sailfish.Silica 1.0

// The apps on the phone as a launcher grid; tapping one starts it on the
// phone (a music or navigation app then shows up in the car through its
// player or its voice).
CarPane {
    id: pane
    title: "Apps"
    readonly property var apps: (pane.car && pane.car.appsSrc) ? pane.car.appsSrc.apps : []

    // A .desktop Icon value: a path, or a name the theme resolves (which
    // also finds an app's own icon under /usr/share/icons).
    function iconSource(icon) {
        if (!icon) return ""
        return icon.charAt(0) === "/" ? "file://" + icon : "image://theme/" + icon
    }

    SilicaFlickable {
        id: flick
        anchors.fill: parent
        contentHeight: grid.height + Theme.paddingLarge
        clip: true
        readonly property int columns: Math.max(3, Math.floor(width / Theme.itemSizeHuge))

        Grid {
            id: grid
            columns: flick.columns
            width: flick.width
            Repeater {
                model: pane.apps
                BackgroundItem {
                    id: cell
                    width: Math.floor(grid.width / flick.columns)
                    height: Theme.itemSizeExtraLarge + Theme.paddingLarge
                    _screenMargin: 0
                    onClicked: pane.car.appsSrc.launch(modelData.id)

                    Image {
                        id: appIcon
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: Theme.paddingMedium
                        width: Theme.iconSizeLauncher; height: width
                        sourceSize.width: width; sourceSize.height: height
                        fillMode: Image.PreserveAspectFit
                        asynchronous: true
                        source: pane.iconSource(modelData.icon)
                        opacity: cell.highlighted ? Theme.opacityHigh : 1
                    }
                    // No icon to show: the app's initial on a tile.
                    Rectangle {
                        visible: appIcon.status !== Image.Ready && appIcon.status !== Image.Loading
                        anchors.fill: appIcon
                        radius: Theme.paddingMedium
                        color: Theme.rgba(pane.car.pal.highlightBackgroundColor, 0.3)
                        Label {
                            anchors.centerIn: parent
                            color: palette.highlightColor
                            font.pixelSize: Theme.fontSizeExtraLarge
                            text: String(modelData.name || "?").charAt(0).toUpperCase()
                        }
                    }
                    // Android apps wear the robot in a corner of their icon.
                    Icon {
                        visible: modelData.android === true
                        x: appIcon.x + appIcon.width - width * 0.6
                        y: appIcon.y + appIcon.height - height * 0.7
                        width: Theme.iconSizeSmall; height: width
                        source: "image://theme/icon-m-android"
                        color: palette.secondaryColor
                    }
                    Label {
                        anchors { top: appIcon.bottom; topMargin: Theme.paddingSmall
                                  left: parent.left; right: parent.right
                                  leftMargin: Theme.paddingSmall; rightMargin: Theme.paddingSmall }
                        horizontalAlignment: Text.AlignHCenter
                        truncationMode: TruncationMode.Fade
                        font.pixelSize: Theme.fontSizeExtraSmall
                        text: modelData.name
                    }
                }
            }
        }
        VerticalScrollDecorator {}
    }
    InfoLabel {
        visible: pane.apps.length === 0
        anchors.verticalCenter: parent.verticalCenter
        text: "No apps found"
    }
}
