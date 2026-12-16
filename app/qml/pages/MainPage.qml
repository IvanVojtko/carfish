import QtQuick 2.0
import Sailfish.Silica 1.0

Page {
    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height

        PullDownMenu {
            MenuItem {
                text: qsTr("Check certificate")
                enabled: !controller.running
                onClicked: controller.refreshCertStatus()
            }
        }

        Column {
            id: column
            width: parent.width
            spacing: Theme.paddingMedium

            PageHeader {
                title: "Carfish"
                description: qsTr("Version %1").arg(controller.version)
            }

            // Primary action: start/stop projection, right on the main screen.
            Button {
                anchors.horizontalCenter: parent.horizontalCenter
                preferredWidth: Theme.buttonWidthLarge
                text: controller.running ? qsTr("Stop") : qsTr("Start")
                onClicked: controller.running ? controller.stop()
                                              : controller.start(modeBox.currentIndex)
            }

            ComboBox {
                id: modeBox
                enabled: !controller.running
                label: qsTr("Connection")
                currentIndex: controller.mode
                menu: ContextMenu {
                    MenuItem { text: qsTr("Wireless (Bluetooth + WiFi)") }
                    MenuItem { text: qsTr("USB (Android Open Accessory)") }
                    MenuItem { text: qsTr("TCP server :5277 (testing)") }
                }
            }

            ValueButton {
                id: autoStartButton
                function summary() {
                    var cars = controller.btCars(), n = 0
                    for (var i = 0; i < cars.length; ++i)
                        if (cars[i].rule === "wireless") ++n
                    var parts = []
                    if (controller.usbAutoStart) parts.push(qsTr("USB"))
                    if (n > 0) parts.push(n === 1 ? qsTr("1 car") : qsTr("%1 cars").arg(n))
                    return parts.length ? parts.join(", ") : qsTr("Off")
                }
                property string summaryText: summary()
                label: qsTr("Automatic start")
                value: summaryText
                description: qsTr("Start Android Auto when a car connects over Bluetooth or USB.")
                onClicked: pageStack.push(Qt.resolvedUrl("AutoStartPage.qml"))
                Connections {
                    target: controller
                    onBtCarsChanged: autoStartButton.summaryText = autoStartButton.summary()
                    onUsbAutoStartChanged: autoStartButton.summaryText = autoStartButton.summary()
                }
            }

            ValueButton {
                label: qsTr("Music player")
                value: controller.mediaApp === "" ? qsTr("None")
                                                  : (controller.appName(controller.mediaApp) || controller.mediaApp)
                description: qsTr("Opened when Android Auto starts. The car shows whichever player "
                                  + "is playing, or this one when none is.")
                onClicked: pageStack.push(Qt.resolvedUrl("PlayerPickerPage.qml"))
            }

            ValueButton {
                function summary() {
                    var a = controller.screenAdjust
                    return a.override || a.touch !== 0 ? qsTr("Adjusted") : qsTr("As the car reports")
                }
                label: qsTr("Car screen")
                value: controller.screenCar === "" ? qsTr("No car yet") : summary()
                description: qsTr("Fix a car UI that is cut off, or taps that land beside your finger.")
                onClicked: pageStack.push(Qt.resolvedUrl("CarScreenPage.qml"))
            }

            TextField {
                width: parent.width
                enabled: !controller.running
                label: qsTr("Certificate chain (PEM)")
                text: controller.certPath
                onTextChanged: controller.certPath = text
            }

            TextField {
                width: parent.width
                enabled: !controller.running
                label: qsTr("Private key (PEM)")
                text: controller.keyPath
                onTextChanged: controller.keyPath = text
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: controller.certStatus.indexOf("Ready") === 0 ? "#34c759" : "#ff6b5b"
                text: controller.certStatus
            }

            SectionHeader { text: qsTr("Maps and routing") }

            ComboBox {
                id: tileBox
                property bool custom: controller.tileUrl !== ""
                label: qsTr("Map tiles")
                currentIndex: custom ? 1 : 0
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("OpenStreetMap")
                        onClicked: { tileBox.custom = false; controller.tileUrl = "" }
                    }
                    MenuItem {
                        text: qsTr("Custom tile server")
                        onClicked: tileBox.custom = true
                    }
                }
            }

            TextField {
                width: parent.width
                visible: tileBox.custom
                label: text !== "" && !controller.validTileUrl(text)
                       ? qsTr("Needs https://, {z}, {x} and {y}; OpenStreetMap is used meanwhile")
                       : qsTr("Tile URL ({z}/{x}/{y}, API key in the URL)")
                placeholderText: "https://tile.example.com/{z}/{x}/{y}.png?apikey=…"
                inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                text: controller.tileUrl
                onTextChanged: controller.tileUrl = text
            }

            ComboBox {
                id: routeBox
                readonly property string fossgis: "https://routing.openstreetmap.de/routed-car"
                property bool custom: controller.routingUrl !== "" && controller.routingUrl !== fossgis
                label: qsTr("Routing")
                currentIndex: custom ? 2 : controller.routingUrl === fossgis ? 1 : 0
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("OSRM demo server")
                        onClicked: { routeBox.custom = false; controller.routingUrl = "" }
                    }
                    MenuItem {
                        text: qsTr("FOSSGIS (routing.openstreetmap.de)")
                        onClicked: { routeBox.custom = false; controller.routingUrl = routeBox.fossgis }
                    }
                    MenuItem {
                        text: qsTr("Custom OSRM server")
                        onClicked: routeBox.custom = true
                    }
                }
            }

            TextField {
                width: parent.width
                visible: routeBox.custom
                label: qsTr("OSRM server URL")
                placeholderText: "https://osrm.example.com"
                inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                text: routeBox.custom ? controller.routingUrl : ""
                onTextChanged: if (routeBox.custom) controller.routingUrl = text
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("The defaults are free, shared servers that can be slow or limit "
                           + "heavy use. Any OSRM-compatible routing server works, and any "
                           + "tile server with {z}/{x}/{y} URLs (put the API key in the URL).")
            }

            SectionHeader { text: qsTr("Live traffic") }

            TextField {
                width: parent.width
                label: qsTr("TomTom API key")
                placeholderText: qsTr("Paste a free TomTom key")
                text: controller.trafficKey
                onTextChanged: controller.trafficKey = text
            }

            TextSwitch {
                text: qsTr("Show traffic on the map")
                description: qsTr("Colours roads by congestion for the area on screen.")
                enabled: controller.trafficKey !== ""
                checked: controller.trafficEnabled
                onClicked: controller.trafficEnabled = checked
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Live traffic needs a free TomTom API key (developer.tomtom.com) — OpenStreetMap has no traffic data.")
            }

            SectionHeader { text: qsTr("Electric car") }

            TextField {
                width: parent.width
                label: qsTr("Usable battery capacity (kWh)")
                placeholderText: qsTr("e.g. 88 for a Mach-E extended range")
                inputMethodHints: Qt.ImhFormattedNumbersOnly
                validator: DoubleValidator { bottom: 0; top: 500; decimals: 1 }
                text: controller.batteryCapacityKwh > 0 ? controller.batteryCapacityKwh.toString() : ""
                onTextChanged: {
                    var v = parseFloat(text.replace(",", "."))
                    controller.batteryCapacityKwh = isNaN(v) ? 0 : v
                }
            }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Lets the car's instrument cluster show the battery left at arrival. Android Auto doesn't report the pack size, so enter it here. Only used if the car reports its charge level.")
            }

            SectionHeader { text: qsTr("Status") }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: controller.state
            }

            SectionHeader { text: qsTr("Log") }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: controller.log
            }
        }

        VerticalScrollDecorator { }
    }
}
