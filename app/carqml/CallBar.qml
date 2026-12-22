import QtQuick 2.6
import Sailfish.Silica 1.0

// A call, while anything but the Phone pane is on screen: a bar docked along
// the top of the content box (CarMain makes room for it), so the map and the
// next turn stay where they are. Who it is and how the call stands, with
// answer and decline while it rings, mute and hang up after. A tap anywhere
// else on it opens the Phone pane, which has the keypad.
Item {
    id: bar
    objectName: "callBar"
    property var car
    readonly property var ph: bar.car ? bar.car.phoneSrc : null
    readonly property bool ringing: !!bar.ph && bar.ph.incoming === true
    readonly property real btn: Theme.itemSizeSmall

    function fmtDur(s) {
        var m = Math.floor(s / 60), sec = s % 60
        return m + ":" + (sec < 10 ? "0" : "") + sec
    }

    Rectangle {
        anchors.fill: parent
        color: bar.car ? bar.car.glassDocked : "black"
    }
    // A hairline where the bar meets the map or a pane.
    Rectangle {
        y: parent.height - height
        width: parent.width; height: Math.max(1, Math.round(Theme.pixelRatio))
        color: bar.car ? bar.car.hairline : "transparent"
    }

    BackgroundItem {
        objectName: "callOpen"
        anchors.fill: parent
        _screenMargin: 0
        onClicked: bar.car.openApp("phone")
    }

    // What the bar holds keeps to the driver's side: on a wide screen the
    // far end is a long reach.
    Item {
        id: block
        width: Math.min(parent.width, Theme.itemSizeHuge * 4)
        height: parent.height
        x: bar.car && bar.car.rhd ? parent.width - width : 0

        Icon {
            id: callIcon
            x: Theme.horizontalPageMargin
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.iconSizeMedium * 0.8; height: width
            source: "image://theme/icon-m-call"
            color: bar.car ? bar.car.go : palette.primaryColor
        }
        Column {
            anchors { left: callIcon.right; leftMargin: Theme.paddingLarge
                      right: buttons.left; rightMargin: Theme.paddingLarge
                      verticalCenter: parent.verticalCenter }
            Label {
                width: parent.width
                truncationMode: TruncationMode.Fade
                font.pixelSize: Theme.fontSizeLarge
                font.family: Theme.fontFamilyHeading
                height: Math.round(implicitHeight * 0.9) // tighter to the line under it
                text: bar.ph ? (bar.ph.callName || bar.ph.callNumber) : ""
            }
            Label {
                width: parent.width
                truncationMode: TruncationMode.Fade
                color: palette.highlightColor
                font.pixelSize: Theme.fontSizeSmall
                text: !bar.ph ? "" : (bar.ph.connected ? bar.fmtDur(bar.ph.callDuration) : bar.ph.callStatus)
            }
        }

        Row {
            id: buttons
            anchors { right: parent.right; rightMargin: Theme.horizontalPageMargin
                      verticalCenter: parent.verticalCenter }
            spacing: Theme.paddingLarge
            // ringing: answer, decline; after: mute, hang up
            Repeater {
                model: [ "first", "second" ]
                MouseArea {
                    id: cb
                    readonly property bool first: index === 0
                    // answer and hang up carry their colour; mute is glass
                    readonly property bool plain: first && !bar.ringing
                    readonly property bool lit: plain && !!bar.ph && bar.ph.muted === true
                    readonly property color tint: first ? bar.car.go : bar.car.danger
                    objectName: first ? (bar.ringing ? "callAnswer" : "callMute")
                                      : (bar.ringing ? "callDecline" : "callHangup")
                    width: bar.btn; height: width
                    onClicked: {
                        if (!bar.ph) return
                        if (!first) bar.ph.hangup()
                        else if (bar.ringing) bar.ph.answer()
                        else bar.ph.toggleMute()
                    }
                    Rectangle {
                        anchors.fill: parent; radius: width / 2
                        color: cb.plain ? Theme.rgba(bar.car.pal.primaryColor, cb.pressed ? 0.25 : 0.12)
                                        : (cb.pressed ? Qt.darker(cb.tint, 1.2) : cb.tint)
                    }
                    Icon {
                        anchors.centerIn: parent
                        width: Theme.iconSizeMedium * 0.8; height: width
                        source: "image://theme/" + (!cb.first ? "icon-l-reject"
                                                    : bar.ringing ? "icon-l-answer" : "icon-m-mic-mute")
                        color: cb.plain ? (cb.lit ? palette.highlightColor : palette.primaryColor) : "white"
                    }
                }
            }
        }
    }
}
