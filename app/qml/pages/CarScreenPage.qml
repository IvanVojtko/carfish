import QtQuick 2.0
import Sailfish.Silica 1.0

// Corrections for a head unit that describes its screen wrongly: the car UI
// cut off or off-centre, or taps landing beside the finger. Kept per car, and
// applied at once while the car is connected.
Page {
    id: page

    readonly property bool haveCar: controller.screenCar !== ""
    readonly property var report: controller.screenReport
    readonly property bool known: report.known === true
    // While this page is open, the car screen outlines its visible area and
    // marks every tap.
    onStatusChanged: controller.screenCalibrating = (status === PageStatus.Active)
    Component.onDestruction: controller.screenCalibrating = false

    function adjusted(changes) {
        var a = controller.screenAdjust, out = {}
        for (var k in a) out[k] = a[k]
        for (var c in changes) out[c] = changes[c]
        return out
    }
    function apply(changes) { controller.setScreenAdjust(adjusted(changes)) }
    // Half the picture on that axis: a margin can't hide more.
    function sideMax(horizontal) {
        return Math.max(1, Math.floor((horizontal ? report.frameWidth : report.frameHeight) / 2))
    }
    // A slider is applied when let go: the car UI moves with every change.
    function applySide(key, value) {
        var v = Math.round(value)
        if (v === controller.screenAdjust[key])
            return
        var c = {}
        c[key] = v
        apply(c)
    }

    // Controls are set from the setting, not bound to it: a Slider or
    // ComboBox the user moved would lose its binding.
    function follow() {
        var a = controller.screenAdjust
        overrideSwitch.checked = a.override === true
        leftSlider.value = a.left
        topSlider.value = a.top
        rightSlider.value = a.right
        bottomSlider.value = a.bottom
        if (touchBox.currentIndex !== a.touch) touchBox.currentIndex = a.touch
    }
    Component.onCompleted: follow()
    Connections {
        target: controller
        onScreenAdjustChanged: page.follow()
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        PullDownMenu {
            enabled: page.haveCar
            MenuItem {
                text: qsTr("Use the car's own values")
                onClicked: controller.resetScreenAdjust()
            }
        }

        Column {
            id: column
            width: parent.width
            spacing: Theme.paddingMedium

            PageHeader {
                title: qsTr("Car screen")
                description: controller.screenCar
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: !page.haveCar
                      ? qsTr("Connect to the car once: the adjustments are kept for each car.")
                      : controller.screenCarConnected
                        ? qsTr("Connected. Changes show on the car screen at once: a red frame marks "
                               + "the edges of the picture and a circle marks every tap while this "
                               + "page is open.")
                        : qsTr("Not connected. Changes apply the next time this car connects.")
            }

            SectionHeader { text: qsTr("What the car reports"); visible: page.known }

            DetailItem {
                visible: page.known
                label: qsTr("Picture")
                value: qsTr("%1 × %2 px").arg(report.frameWidth).arg(report.frameHeight)
            }
            DetailItem {
                visible: page.known
                label: qsTr("Margins")
                value: qsTr("left %1, top %2, right %3, bottom %4")
                       .arg(report.left).arg(report.top).arg(report.right).arg(report.bottom)
            }
            DetailItem {
                visible: page.known
                label: qsTr("Touch panel")
                value: report.panelWidth > 0 && report.panelHeight > 0
                       ? qsTr("%1 × %2").arg(report.panelWidth).arg(report.panelHeight)
                       : qsTr("not declared")
            }

            SectionHeader { text: qsTr("Margins"); visible: page.haveCar }

            TextSwitch {
                id: overrideSwitch
                visible: page.haveCar
                enabled: page.known
                text: qsTr("Set the margins myself")
                description: page.known
                             ? qsTr("When the car UI is cut off at an edge or leaves a black band. "
                                    + "Pixels of the picture the car hides on each side; move them "
                                    + "until the red frame just shows on all four sides.")
                             : qsTr("Available once this car has connected with this version.")
                onClicked: {
                    var a = controller.screenAdjust
                    // Start from the car's own margins the first time.
                    if (checked && a.left === 0 && a.top === 0 && a.right === 0 && a.bottom === 0)
                        page.apply({ override: true, left: report.left, top: report.top,
                                     right: report.right, bottom: report.bottom })
                    else
                        page.apply({ override: checked })
                }
            }

            Slider {
                id: leftSlider
                width: parent.width
                visible: page.haveCar && overrideSwitch.checked
                label: qsTr("Left")
                minimumValue: 0
                maximumValue: page.sideMax(true)
                stepSize: 1
                valueText: qsTr("%1 px").arg(Math.round(value))
                onDownChanged: if (!down) page.applySide("left", value)
            }

            Slider {
                id: rightSlider
                width: parent.width
                visible: page.haveCar && overrideSwitch.checked
                label: qsTr("Right")
                minimumValue: 0
                maximumValue: page.sideMax(true)
                stepSize: 1
                valueText: qsTr("%1 px").arg(Math.round(value))
                onDownChanged: if (!down) page.applySide("right", value)
            }

            Slider {
                id: topSlider
                width: parent.width
                visible: page.haveCar && overrideSwitch.checked
                label: qsTr("Top")
                minimumValue: 0
                maximumValue: page.sideMax(false)
                stepSize: 1
                valueText: qsTr("%1 px").arg(Math.round(value))
                onDownChanged: if (!down) page.applySide("top", value)
            }

            Slider {
                id: bottomSlider
                width: parent.width
                visible: page.haveCar && overrideSwitch.checked
                label: qsTr("Bottom")
                minimumValue: 0
                maximumValue: page.sideMax(false)
                stepSize: 1
                valueText: qsTr("%1 px").arg(Math.round(value))
                onDownChanged: if (!down) page.applySide("bottom", value)
            }

            SectionHeader { text: qsTr("Touch"); visible: page.haveCar }

            ComboBox {
                id: touchBox
                visible: page.haveCar
                label: qsTr("Touch coordinates")
                menu: ContextMenu {
                    MenuItem { text: qsTr("Automatic"); onClicked: page.apply({ touch: 0 }) }
                    MenuItem { text: qsTr("Visible picture, 1:1"); onClicked: page.apply({ touch: 1 }) }
                    MenuItem { text: qsTr("Scaled from the touch panel"); onClicked: page.apply({ touch: 2 }) }
                    MenuItem { text: qsTr("Whole picture, 1:1"); onClicked: page.apply({ touch: 3 }) }
                }
                description: qsTr("If taps land beside your finger, try each in turn while tapping the "
                                  + "car screen near its corners: the circle shows where a tap landed. "
                                  + "Set the margins first.")
            }
        }

        VerticalScrollDecorator { }
    }
}
