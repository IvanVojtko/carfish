import QtQuick 2.6
import Sailfish.Silica 1.0

// On-screen keyboard for the car (usable while moving, so a passenger can
// enter a destination): digits, QWERTY, then space, backspace and an action
// key. Drawn like Silica's own keyboard: bare letters, the pressed key lit.
Item {
    id: kb
    property var car
    property string actionText: "Search"
    signal typed(string ch)
    signal backspace()
    signal accepted()

    readonly property var rows: [ "1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm" ]
    readonly property real gapX: Theme.paddingSmall
    // (given more height than it needs, the keys stay a key's size and sit
    // in the middle of it)
    readonly property real rowH: Math.min(Math.round(Theme.itemSizeSmall * 1.2),
                                          Math.floor((height - Theme.paddingMedium * 2) / (rows.length + 1)))
    readonly property real keyW: Math.floor((width - Theme.paddingLarge * 2 - gapX * 9) / 10)

    // A darker band, like the keyboard's own background on the phone.
    Rectangle {
        anchors.fill: parent
        color: !kb.car ? "transparent" : (kb.car.night ? Theme.rgba("black", 0.4)
                                                       : Theme.rgba(kb.car.pal.primaryColor, 0.07))
    }
    MouseArea { anchors.fill: parent } // gaps between keys do nothing

    Component {
        id: keyCap
        MouseArea {
            id: key
            objectName: "key-" + (label !== "" ? label : "backspace")
            property string label: ""
            property string iconSource: ""
            property bool accent: false     // the action key
            signal tapped()
            readonly property bool down: pressed && containsMouse
            onClicked: tapped()
            Rectangle {
                anchors.fill: parent
                anchors.margins: Math.round(Theme.paddingSmall / 2)
                radius: Theme.paddingSmall
                color: key.down ? kb.car.wash
                                : (key.accent ? Theme.rgba(kb.car.pal.highlightBackgroundColor, 0.3)
                                              : Theme.rgba(kb.car.pal.primaryColor, 0.0))
            }
            Label {
                visible: key.iconSource === ""
                anchors.centerIn: parent
                text: key.label
                color: key.down || key.accent ? palette.highlightColor : palette.primaryColor
                font.pixelSize: key.label.length > 1 ? Theme.fontSizeMedium : Theme.fontSizeLarge
            }
            Icon {
                visible: key.iconSource !== ""
                anchors.centerIn: parent
                width: Theme.iconSizeSmallPlus; height: width
                source: key.iconSource
                highlighted: key.down
            }
        }
    }

    Column {
        x: Theme.paddingLarge; y: Math.round((kb.height - kb.rowH * (kb.rows.length + 1)) / 2)
        width: parent.width - Theme.paddingLarge * 2
        Repeater {
            model: kb.rows
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: kb.gapX
                readonly property string letters: modelData
                Repeater {
                    model: parent.letters.length
                    Loader {
                        width: kb.keyW; height: kb.rowH
                        sourceComponent: keyCap
                        readonly property string ch: parent.letters.charAt(index)
                        onLoaded: {
                            item.label = ch
                            item.tapped.connect(function() { kb.typed(ch) })
                        }
                    }
                }
            }
        }
        // bottom row: space, backspace, the action
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: kb.gapX
            Loader {
                width: kb.keyW * 5 + kb.gapX * 4; height: kb.rowH
                sourceComponent: keyCap
                onLoaded: { item.label = "space"; item.tapped.connect(function() { kb.typed(" ") }) }
                // the space bar shows as a bar, like the phone keyboard's
                Rectangle {
                    anchors.centerIn: parent
                    width: parent.width - Theme.paddingLarge * 2
                    height: parent.height - Theme.paddingMedium * 2
                    radius: Theme.paddingSmall
                    color: kb.car ? Theme.rgba(kb.car.pal.primaryColor, 0.08) : "transparent"
                }
            }
            Loader {
                width: kb.keyW * 2 + kb.gapX; height: kb.rowH
                sourceComponent: keyCap
                onLoaded: {
                    item.iconSource = "image://theme/icon-m-backspace-keypad"
                    item.tapped.connect(function() { kb.backspace() })
                }
            }
            Loader {
                id: actionKey
                width: kb.keyW * 3 + kb.gapX * 2; height: kb.rowH
                sourceComponent: keyCap
                onLoaded: { item.accent = true; item.tapped.connect(function() { kb.accepted() }) }
                Binding { target: actionKey.item; property: "label"; value: kb.actionText }
                Binding { target: actionKey.item; property: "objectName"; value: "key-action" }
            }
        }
    }
}
