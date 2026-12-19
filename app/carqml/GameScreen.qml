import QtQuick 2.6
import Sailfish.Silica 1.0
import Carfish.Games 1.0

// The Entertainment pane: games for a parked car. For now DOOM, one row per
// game file found on the phone (DoomGame scans Documents/Doom and friends).
// The game runs only while the car reports it is parked: DoomGame enforces
// that (pauses, refuses to start/resume); this pane shows why.
//
// Loaded by CarMain into its content box; `car` is CarMain's root (sizes and
// colours: always read through it, see the binding note there).
CarPane {
    id: pane
    title: "Entertainment"
    // A running game gets the whole pane, on black.
    headerVisible: !pane.playing

    readonly property var game: pane.car ? pane.car.gamesSrc : null
    readonly property bool parked: !!pane.car && pane.car.hasCar && carScreen.parked
    readonly property bool playing: !!pane.game && pane.game.running

    // While playing, the 4:3 picture and the Exit button never overlap: the
    // button gets a strip beside the picture (above it on a tall screen),
    // and the picture shrinks only when the screen has no room to spare.
    readonly property real exitW: Theme.buttonWidthTiny * 1.6
    readonly property real exitH: Theme.itemSizeExtraSmall
    readonly property real exitMargin: Theme.paddingMedium
    readonly property real sideStripW: pane.exitW + pane.exitMargin * 2
    readonly property real topStripH: pane.exitH + pane.exitMargin * 2
    readonly property real sidePicW: Math.min(pane.width - pane.sideStripW, pane.height * 4 / 3)
    readonly property real topPicW: Math.min(pane.width, (pane.height - pane.topStripH) * 4 / 3)
    readonly property bool sideStrip: pane.sidePicW >= pane.topPicW
    readonly property real picW: Math.max(0, pane.sideStrip ? pane.sidePicW : pane.topPicW)
    readonly property real picH: pane.picW * 3 / 4
    // Centred when both sides have room, else moved away from the strip.
    readonly property real picX: pane.sideStrip
            ? Math.min((pane.width - pane.picW) / 2, pane.width - pane.sideStripW - pane.picW)
            : (pane.width - pane.picW) / 2
    readonly property real picY: pane.sideStrip
            ? (pane.height - pane.picH) / 2
            : Math.max((pane.height - pane.picH) / 2, pane.topStripH)

    Component.onCompleted: if (pane.game) pane.game.rescan()

    // ------------------------------------------------------------ launcher
    SilicaFlickable {
        anchors.fill: parent
        visible: !pane.playing
        contentHeight: launcher.height + Theme.paddingLarge
        clip: true

        Column {
            id: launcher
            width: parent.width

            // Why the games are dimmed: the car isn't parked (or not known to be).
            Item {
                visible: !pane.parked
                width: parent.width
                height: lockText.height + Theme.paddingLarge * 2
                Rectangle {
                    anchors { fill: parent; leftMargin: Theme.horizontalPageMargin
                              rightMargin: Theme.horizontalPageMargin; topMargin: Theme.paddingSmall
                              bottomMargin: Theme.paddingSmall }
                    radius: Theme.paddingMedium
                    color: Theme.rgba(pane.car.caution, 0.18)
                }
                Icon {
                    id: lockIcon
                    x: Theme.horizontalPageMargin + Theme.paddingLarge
                    anchors.verticalCenter: parent.verticalCenter
                    width: Theme.iconSizeSmallPlus; height: width
                    source: "image://theme/icon-m-car"
                    color: pane.car.caution
                }
                Label {
                    id: lockText
                    anchors { left: lockIcon.right; leftMargin: Theme.paddingMedium
                              right: parent.right; rightMargin: Theme.horizontalPageMargin + Theme.paddingLarge
                              verticalCenter: parent.verticalCenter }
                    wrapMode: Text.Wrap
                    text: "Games are available only when the car is parked"
                }
            }

            Repeater {
                model: pane.game ? pane.game.wads : []
                ListItem {
                    contentHeight: Theme.itemSizeLarge
                    _screenMargin: 0
                    enabled: pane.parked
                    opacity: pane.parked ? 1 : Theme.opacityLow
                    onClicked: pane.game.start(modelData.path)
                    Rectangle {
                        id: badge
                        x: Theme.horizontalPageMargin
                        anchors.verticalCenter: parent.verticalCenter
                        width: Theme.itemSizeLarge - Theme.paddingMedium * 2; height: width
                        radius: Theme.paddingSmall
                        color: "#8b1a1a"
                        Text {
                            anchors.centerIn: parent
                            color: "#ffd24a"; font.bold: true; font.pixelSize: parent.height * 0.26
                            text: "DOOM"
                        }
                    }
                    Column {
                        anchors { left: badge.right; leftMargin: Theme.paddingLarge
                                  right: parent.right; rightMargin: Theme.horizontalPageMargin
                                  verticalCenter: parent.verticalCenter }
                        Label {
                            width: parent.width
                            truncationMode: TruncationMode.Fade
                            text: modelData.title
                        }
                        Label {
                            width: parent.width
                            truncationMode: TruncationMode.Fade
                            color: highlighted ? palette.secondaryHighlightColor : palette.secondaryColor
                            font.pixelSize: Theme.fontSizeExtraSmall
                            text: modelData.file
                        }
                    }
                }
            }

            // No game data yet: say where to put it.
            Column {
                visible: !!pane.game && pane.game.wads.length === 0
                width: parent.width
                spacing: Theme.paddingLarge
                Item { width: 1; height: Theme.paddingLarge }
                InfoLabel { text: "No DOOM game files found" }
                Label {
                    x: Theme.horizontalPageMargin * 2; width: parent.width - x * 2
                    horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap
                    color: palette.secondaryColor
                    font.pixelSize: Theme.fontSizeSmall
                    text: "Copy doom.wad, doom2.wad or the free shareware doom1.wad to "
                          + (pane.game ? pane.game.wadHint : "Documents/Doom") + " on the phone."
                }
                Button {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: "Look again"
                    onClicked: pane.game.rescan()
                }
            }

            Label {
                visible: !!pane.game && pane.game.error !== ""
                x: Theme.horizontalPageMargin; width: parent.width - x * 2
                topPadding: Theme.paddingLarge
                horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap
                color: pane.car.danger
                font.pixelSize: Theme.fontSizeSmall
                text: pane.game ? pane.game.error : ""
            }
        }
        VerticalScrollDecorator {}
    }

    // ---------------------------------------------------------------- game
    Rectangle {
        anchors.fill: parent
        visible: pane.playing
        color: "black"
    }
    DoomView {
        id: view
        x: pane.picX; y: pane.picY
        width: pane.picW; height: pane.picH
        // Nothing of the game shows unless it is actually running (parked).
        visible: pane.playing && !pane.game.paused && pane.parked
        game: pane.game
    }

    // What sits over the game is always light on black, whatever the scheme.
    SilicaControl {
        anchors.fill: parent
        visible: pane.playing
        palette.colorScheme: Theme.LightOnDark

        // Leave the game (it also quits from its own menu).
        Button {
            anchors { top: parent.top; right: parent.right; margins: pane.exitMargin }
            preferredWidth: pane.exitW
            height: pane.exitH
            text: "Exit"
            onClicked: pane.game.stop()
        }

        // No controller: the game needs one.
        Rectangle {
            visible: !!pane.game && !pane.game.paused && pane.game.controller === ""
            anchors { bottom: parent.bottom; bottomMargin: Theme.paddingLarge
                      horizontalCenter: parent.horizontalCenter }
            width: padHint.implicitWidth + Theme.paddingLarge * 2
            height: padHint.implicitHeight + Theme.paddingMedium * 2
            radius: Theme.paddingMedium
            color: Theme.rgba("black", 0.8)
            Label {
                id: padHint
                anchors.centerIn: parent
                font.pixelSize: Theme.fontSizeSmall
                text: "Connect a Bluetooth game controller to play"
            }
        }

        // Paused: the car moved, or the pane was left. Resume only when parked.
        Column {
            visible: !!pane.game && pane.game.paused
            anchors.centerIn: parent
            width: parent.width * 0.8
            spacing: Theme.paddingLarge
            Label {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                color: palette.highlightColor
                font.pixelSize: Theme.fontSizeHuge
                font.family: Theme.fontFamilyHeading
                text: "Paused"
            }
            Label {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap
                color: palette.secondaryColor
                text: pane.parked ? (pane.game && pane.game.title ? pane.game.title : "DOOM")
                                  : "The game continues when the car is parked"
            }
            Button {
                visible: pane.parked
                anchors.horizontalCenter: parent.horizontalCenter
                text: "Resume"
                onClicked: pane.game.resume()
            }
        }
    }
}
