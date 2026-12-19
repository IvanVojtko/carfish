import QtQuick 2.0
import Sailfish.Silica 1.0

// What connecting to a car does on its own (carfish-autostartd acts on these):
// a USB cable starts wired Android Auto, and each paired car can start
// wireless Android Auto when it connects over Bluetooth.
Page {
    id: page

    property var cars: []
    function reload() { cars = controller.btCars() }

    onStatusChanged: if (status === PageStatus.Activating) reload()
    Connections {
        target: controller
        onBtCarsChanged: page.reload()
    }

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        PullDownMenu {
            MenuItem {
                text: qsTr("Refresh")
                onClicked: page.reload()
            }
        }

        Column {
            id: column
            width: parent.width
            spacing: Theme.paddingMedium

            PageHeader { title: qsTr("Automatic start") }

            TextSwitch {
                text: qsTr("When a USB cable is plugged in")
                description: controller.protocol === 1
                             ? qsTr("Starts MirrorLink (the protocol chosen on the main page): the USB "
                                    + "becomes a network for the car at once. If no MirrorLink car "
                                    + "answers within 30 s (a computer or charger), normal USB comes back.")
                             : qsTr("Starts wired Android Auto. If no car answers within 15 s "
                                    + "(a computer or charger), normal USB comes back. A cable "
                                    + "takes over from wireless Android Auto.")
                checked: controller.usbAutoStart
                onClicked: controller.usbAutoStart = checked
            }

            SectionHeader { text: qsTr("When a car connects over Bluetooth") }

            Repeater {
                model: page.cars
                ComboBox {
                    width: column.width
                    label: modelData.name + (modelData.connected ? "  ·  " + qsTr("connected") : "")
                    description: modelData.androidAuto
                                 ? qsTr("Supports wireless Android Auto")
                                 : qsTr("Doesn't advertise wireless Android Auto")
                    currentIndex: modelData.rule === "wireless" ? 0 : 1
                    menu: ContextMenu {
                        MenuItem {
                            text: qsTr("Start wireless Android Auto")
                            onClicked: controller.setBtCarRule(modelData.address, "wireless")
                        }
                        MenuItem {
                            text: qsTr("Do nothing")
                            onClicked: controller.setBtCarRule(modelData.address, "off")
                        }
                    }
                }
            }

            Label {
                visible: page.cars.length === 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: qsTr("No paired cars. Pair your car in Settings → Bluetooth.")
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Works while Carfish is closed. When the car disconnects, Android "
                           + "Auto stops, and Carfish closes again if it was opened for the car. "
                           + "Headphones, watches and computers aren't listed.")
            }
        }

        VerticalScrollDecorator { }
    }
}
