import QtQuick 2.6
import Carfish.Games 1.0

// The Entertainment pane: games for a parked car. For now DOOM, one tile per
// game file found on the phone (DoomGame scans Documents/Doom and friends).
// The game runs only while the car reports it is parked: DoomGame enforces
// that (pauses, refuses to start/resume); this pane shows why.
//
// Loaded by CarMain into its content box; `ui` is CarMain's root (sizes and
// colours: always read through it, see the bare-sibling binding note there).
Rectangle {
    id: pane
    property var ui
    readonly property var game: (typeof games !== "undefined") ? games : null
    readonly property bool parked: typeof carScreen !== "undefined" && !!carScreen && carScreen.parked
    readonly property bool playing: !!pane.game && pane.game.running
    readonly property real u: pane.ui ? pane.ui.unit : 400
    readonly property real gap: pane.ui ? pane.ui.pad : 10

    // While playing, the 4:3 picture and the Exit button never overlap: the
    // button gets a strip beside the picture (above it on a tall screen),
    // and the picture shrinks only when the screen has no room to spare.
    readonly property real exitW: pane.u * 0.16
    readonly property real exitH: pane.u * 0.09
    readonly property real exitMargin: pane.gap * 0.6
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

    radius: pane.playing ? 0 : (pane.ui ? pane.ui.rad : 8)
    color: pane.playing ? "black" : (pane.ui ? pane.ui.surface : "#14181d")
    clip: true

    Component.onCompleted: if (pane.game) pane.game.rescan()

    // ------------------------------------------------------------ launcher
    Item {
        anchors.fill: parent
        visible: !pane.playing

        Text {
            id: title
            x: pane.gap * 1.3; y: pane.gap
            color: pane.ui.fg; font.bold: true; font.pixelSize: pane.u * 0.05
            text: "Entertainment"
        }

        // Why the tiles are dimmed: the car isn't parked (or not known to be).
        Rectangle {
            id: lockBanner
            visible: !pane.parked
            anchors.left: parent.left; anchors.right: parent.right
            anchors.top: title.bottom
            anchors.margins: pane.gap
            height: lockText.implicitHeight + pane.gap * 1.6
            radius: pane.ui.rad * 0.8
            color: "#3a2a0a"
            Text {
                id: lockText
                anchors.centerIn: parent
                width: parent.width - pane.gap * 2
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: "#ffcf66"; font.pixelSize: pane.u * 0.034
                text: "Games are available only when the car is parked"
            }
        }

        Flow {
            id: tiles
            anchors.left: parent.left; anchors.right: parent.right
            anchors.top: lockBanner.visible ? lockBanner.bottom : title.bottom
            anchors.margins: pane.gap
            spacing: pane.gap
            Repeater {
                model: pane.game ? pane.game.wads : []
                Rectangle {
                    width: Math.round((tiles.width - pane.gap) / 2)
                    height: pane.u * 0.2
                    radius: pane.ui.rad * 0.8
                    color: tileArea.pressed && pane.parked ? "#7c3aed" : pane.ui.surface2
                    opacity: pane.parked ? 1 : 0.45
                    Rectangle {
                        id: badge
                        x: pane.gap; anchors.verticalCenter: parent.verticalCenter
                        width: parent.height - pane.gap * 2; height: width
                        radius: width * 0.18
                        color: "#8b1a1a"
                        Text {
                            anchors.centerIn: parent
                            color: "#ffd24a"; font.bold: true; font.pixelSize: parent.height * 0.24
                            text: "DOOM"
                        }
                    }
                    Column {
                        anchors.left: badge.right; anchors.leftMargin: pane.gap
                        anchors.right: parent.right; anchors.rightMargin: pane.gap
                        anchors.verticalCenter: parent.verticalCenter
                        Text {
                            width: parent.width; elide: Text.ElideRight
                            color: pane.ui.fg; font.bold: true; font.pixelSize: pane.u * 0.04
                            text: modelData.title
                        }
                        Text {
                            width: parent.width; elide: Text.ElideRight
                            color: pane.ui.dim; font.pixelSize: pane.u * 0.028
                            text: modelData.file
                        }
                    }
                    MouseArea {
                        id: tileArea
                        anchors.fill: parent
                        enabled: pane.parked
                        onClicked: pane.game.start(modelData.path)
                    }
                }
            }
        }

        // No game data yet: say where to put it.
        Column {
            visible: !!pane.game && pane.game.wads.length === 0
            anchors.centerIn: parent
            width: parent.width * 0.8
            spacing: pane.gap
            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap
                color: pane.ui.fg; font.pixelSize: pane.u * 0.04
                text: "No DOOM game files found"
            }
            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap
                color: pane.ui.dim; font.pixelSize: pane.u * 0.03
                text: "Copy doom.wad, doom2.wad or the free shareware doom1.wad to "
                      + (pane.game ? pane.game.wadHint : "Documents/Doom") + " on the phone."
            }
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                width: pane.u * 0.4; height: pane.u * 0.11
                radius: height / 2
                color: againArea.pressed ? pane.ui.accent : pane.ui.surface2
                Text {
                    anchors.centerIn: parent
                    color: pane.ui.fg; font.pixelSize: pane.u * 0.034
                    text: "Look again"
                }
                MouseArea { id: againArea; anchors.fill: parent; onClicked: pane.game.rescan() }
            }
        }

        Text {
            visible: !!pane.game && pane.game.error !== ""
            anchors.bottom: parent.bottom; anchors.bottomMargin: pane.gap
            anchors.horizontalCenter: parent.horizontalCenter
            width: parent.width - pane.gap * 2
            horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap
            color: "#ff6b6b"; font.pixelSize: pane.u * 0.03
            text: pane.game ? pane.game.error : ""
        }
    }

    // ---------------------------------------------------------------- game
    DoomView {
        id: view
        x: pane.picX; y: pane.picY
        width: pane.picW; height: pane.picH
        // Nothing of the game shows unless it is actually running (parked).
        visible: pane.playing && !pane.game.paused && pane.parked
        game: pane.game
    }

    // Leave the game (it also quits from its own menu).
    Rectangle {
        visible: pane.playing
        z: 2
        anchors.top: parent.top; anchors.right: parent.right
        anchors.margins: pane.exitMargin
        width: pane.exitW; height: pane.exitH
        radius: height / 2
        color: exitArea.pressed ? "#7c3aed" : "#cc1a1f25"
        Text {
            anchors.centerIn: parent
            color: "white"; font.pixelSize: pane.u * 0.032
            text: "Exit"
        }
        MouseArea { id: exitArea; anchors.fill: parent; onClicked: pane.game.stop() }
    }

    // No controller: the game needs one.
    Rectangle {
        visible: pane.playing && !pane.game.paused && pane.game.controller === ""
        z: 2
        anchors.bottom: parent.bottom; anchors.bottomMargin: pane.gap
        anchors.horizontalCenter: parent.horizontalCenter
        width: padHint.implicitWidth + pane.gap * 2; height: padHint.implicitHeight + pane.gap
        radius: height / 2
        color: "#cc1a1f25"
        Text {
            id: padHint
            anchors.centerIn: parent
            color: "white"; font.pixelSize: pane.u * 0.03
            text: "Connect a Bluetooth game controller to play"
        }
    }

    // Paused: the car moved, or the pane was left. Resume only when parked.
    Column {
        visible: pane.playing && pane.game.paused
        z: 1
        anchors.centerIn: parent
        width: parent.width * 0.8
        spacing: pane.gap * 1.2
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            color: "white"; font.bold: true; font.pixelSize: pane.u * 0.06
            text: "Paused"
        }
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap
            color: "#c8d0d8"; font.pixelSize: pane.u * 0.034
            text: pane.parked ? (pane.game && pane.game.title ? pane.game.title : "DOOM")
                              : "The game continues when the car is parked"
        }
        Rectangle {
            visible: pane.parked
            anchors.horizontalCenter: parent.horizontalCenter
            width: pane.u * 0.4; height: pane.u * 0.12
            radius: height / 2
            color: resumeArea.pressed ? "#5b21b6" : "#7c3aed"
            Text {
                anchors.centerIn: parent
                color: "white"; font.bold: true; font.pixelSize: pane.u * 0.04
                text: "Resume"
            }
            MouseArea { id: resumeArea; anchors.fill: parent; onClicked: pane.game.resume() }
        }
    }
}
