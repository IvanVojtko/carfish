import QtQuick 2.6
import Sailfish.Silica 1.0

// The phone's mobile signal and battery, small, under the rail's clock.
// One signal meter per SIM card, in slot order: a phone with two shows two.
// Nothing stands for an empty slot, or for what the phone does not report.
Grid {
    id: row
    property var car
    // A rail along the side is too narrow for two meters and the battery in
    // one line: then the battery has its own.
    property bool narrow: false
    readonly property bool stacked: row.narrow && row.sims.length > 1 && row.battery >= 0
    readonly property var status: row.car ? row.car.statusSrc : null
    readonly property var sims: row.status && row.status.sims ? row.status.sims : []
    readonly property int battery: row.status && row.status.battery !== undefined ? row.status.battery : -1
    readonly property bool charging: !!row.status && row.status.charging === true
    readonly property color ink: row.car ? row.car.pal.primaryColor : "white"
    readonly property real glyphH: Math.round(Theme.fontSizeExtraSmall * 0.8)
    visible: row.sims.length > 0 || row.battery >= 0
    columns: row.stacked ? 1 : 2
    columnSpacing: Theme.paddingSmall
    horizontalItemAlignment: Grid.AlignHCenter
    verticalItemAlignment: Grid.AlignVCenter

    Row {
        visible: row.sims.length > 0
        spacing: Theme.paddingSmall
        Repeater {
            model: row.sims
            Item {   // five bars; the ones the signal does not reach stay faint
                id: meter
                objectName: "signal-" + index
                readonly property int bars: modelData.bars
                readonly property real barW: Math.max(2, Math.round(row.glyphH * 0.16))
                readonly property real gap: Math.max(1, Math.round(barW * 0.4))
                width: 5 * barW + 4 * gap; height: row.glyphH
                Repeater {
                    model: 5
                    Rectangle {
                        x: index * (meter.barW + meter.gap)
                        width: meter.barW
                        height: Math.round(meter.height * (0.28 + 0.18 * index))
                        y: meter.height - height
                        color: index < meter.bars ? row.ink : Theme.rgba(row.ink, 0.28)
                    }
                }
            }
        }
    }

    Row {
        id: batt
        objectName: "phone-battery"
        visible: row.battery >= 0
        spacing: Math.round(Theme.paddingSmall / 2)
        // Green while it charges; running low, the colours of the trip card's.
        readonly property color ink: !row.car ? "white"
                                     : row.charging ? row.car.go
                                     : row.battery <= 10 ? row.car.danger
                                     : row.battery <= 20 ? row.car.caution : row.ink
        Item {   // an upright battery, filled from the bottom
            id: glyph
            anchors.verticalCenter: parent.verticalCenter
            width: Math.round(row.glyphH * 0.56); height: row.glyphH
            readonly property real line: Math.max(1, Math.round(row.glyphH * 0.09))
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                width: Math.round(parent.width * 0.45); height: glyph.line * 1.5
                color: batt.ink
            }
            Rectangle {
                id: body
                y: glyph.line * 1.5; width: parent.width; height: parent.height - y
                radius: glyph.line
                color: "transparent"
                border.width: glyph.line; border.color: batt.ink
            }
            Rectangle {
                readonly property real room: body.height - glyph.line * 4
                x: glyph.line * 2; width: parent.width - x * 2
                height: Math.max(glyph.line, room * row.battery / 100)
                y: body.y + body.height - glyph.line * 2 - height
                color: batt.ink
            }
        }
        Label {
            anchors.verticalCenter: parent.verticalCenter
            color: batt.ink
            font.pixelSize: Theme.fontSizeExtraSmall
            text: row.battery + "%"
        }
    }
}
