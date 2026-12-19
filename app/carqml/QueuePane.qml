import QtQuick 2.6
import Sailfish.Silica 1.0

// The play queue: the current player's track list (from MPRIS TrackList).
// Tap a row to jump to that song. Opened by tapping the cover.
CarPane {
    id: pane
    readonly property var player: pane.car ? pane.car.mediaSrc : null
    readonly property bool has: !!pane.car && pane.car.hasMedia
    title: qsTr("Up next")
    description: pane.has && pane.player.title ? pane.player.title : ""

    headerContent.children: [
        Button {
            x: Theme.horizontalPageMargin
            anchors.verticalCenter: parent.verticalCenter
            preferredWidth: Theme.buttonWidthExtraSmall
            text: qsTr("Close")
            onClicked: pane.car.showQueue = false
        }
    ]

    SilicaListView {
        id: queueList
        anchors.fill: parent
        clip: true
        model: pane.has ? pane.player.queue : []
        delegate: ListItem {
            id: row
            contentHeight: Theme.itemSizeSmall + Theme.paddingSmall
            _screenMargin: 0
            readonly property bool current: modelData.current === true
            onClicked: { pane.player.goToTrack(modelData.id); pane.car.showQueue = false }
            GlassItem {   // the track that is playing
                visible: row.current
                x: Theme.horizontalPageMargin - width / 2 + Theme.paddingSmall
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.itemSizeExtraSmall; height: width
                radius: 0.14; falloffRadius: 0.17
                color: palette.highlightColor
                cache: false
                pattern: Qt.resolvedUrl("glass-pattern.png")  // see CarSwitch.qml
            }
            Column {
                anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter
                          leftMargin: Theme.horizontalPageMargin + Theme.paddingLarge
                          rightMargin: Theme.horizontalPageMargin }
                Label {
                    width: parent.width
                    truncationMode: TruncationMode.Fade
                    color: row.current || row.highlighted ? palette.highlightColor : palette.primaryColor
                    text: modelData.title ? modelData.title : qsTr("Unknown track")
                }
                Label {
                    width: parent.width
                    truncationMode: TruncationMode.Fade
                    color: row.highlighted ? palette.secondaryHighlightColor : palette.secondaryColor
                    font.pixelSize: Theme.fontSizeExtraSmall
                    text: modelData.artist ? modelData.artist : ""
                }
            }
        }
        VerticalScrollDecorator {}
    }
    InfoLabel {
        visible: queueList.count === 0
        anchors.verticalCenter: parent.verticalCenter
        text: qsTr("No track list available from this player")
    }
}
