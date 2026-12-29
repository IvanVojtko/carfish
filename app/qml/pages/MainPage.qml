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
                enabled: controller.running || !protocolBox.carPlay
                text: controller.running ? qsTr("Stop") : qsTr("Start")
                onClicked: {
                    if (controller.running)
                        controller.stop()
                    else if (protocolBox.mirrorLink)
                        controller.startMirrorLink()
                    else
                        controller.start(modeBox.currentIndex)
                }
            }

            // A destination typed on the phone goes to the car screen.
            ValueButton {
                readonly property var sent: controller.sentDestination
                readonly property bool waiting: sent.label !== undefined
                label: qsTr("Destination")
                value: waiting ? String(sent.label).split(",")[0] : qsTr("Search on the phone")
                description: waiting
                             ? (controller.running ? qsTr("Waiting for the car screen.")
                                                   : qsTr("Opens on the car screen when a car connects."))
                             : qsTr("Type it with the phone's keyboard: the car screen shows the routes there.")
                onClicked: pageStack.push(Qt.resolvedUrl("DestinationPage.qml"))
            }

            ComboBox {
                id: protocolBox
                // 0 Android Auto, 1 MirrorLink: controller.protocol. 2 CarPlay
                // is only shown here (not implemented), never saved.
                readonly property bool androidAuto: currentIndex === 0
                readonly property bool mirrorLink: currentIndex === 1
                readonly property bool carPlay: currentIndex === 2
                property bool ready: false
                // Set from the setting, not bound to it: Silica sets
                // currentIndex itself while the menu fills.
                function follow() {
                    var i = controller.running ? (controller.mirrorLinkRunning ? 1 : 0) : controller.protocol
                    if (!carPlay || controller.running) {
                        if (currentIndex !== i) currentIndex = i
                    }
                }
                enabled: !controller.running
                label: qsTr("Protocol")
                description: mirrorLink
                             ? qsTr("Not yet tried in a car. For cars without Android Auto: "
                                    + "over USB only, shown only while the car is parked, "
                                    + "and sound goes over Bluetooth.")
                             : ""
                Component.onCompleted: { follow(); ready = true }
                onCurrentIndexChanged: if (ready && currentIndex >= 0 && currentIndex < 2
                                               && currentIndex !== controller.protocol)
                                           controller.protocol = currentIndex
                Connections {
                    target: controller
                    onProtocolChanged: protocolBox.follow()
                    onRunningChanged: protocolBox.follow()
                }
                menu: ContextMenu {
                    MenuItem { text: qsTr("Android Auto") }
                    MenuItem { text: qsTr("MirrorLink (experimental)") }
                    MenuItem { text: qsTr("CarPlay (coming soon)") }
                }
            }

            Label {
                visible: protocolBox.carPlay
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeLarge
                color: Theme.highlightColor
                text: qsTr("CarPlay: coming soon")
            }

            ComboBox {
                id: mlProfileBox
                visible: protocolBox.mirrorLink
                property var profiles: controller.mirrorLinkProfiles
                property bool ready: false
                function follow() {
                    var i = Math.max(0, profiles.indexOf(controller.mirrorLinkProfile))
                    if (currentIndex !== i) currentIndex = i
                }
                label: qsTr("Car compatibility")
                description: qsTr("How the phone describes itself to the car. If the car lists "
                                  + "Carfish but never shows it, try the next one.")
                Component.onCompleted: { follow(); ready = true }
                onCurrentIndexChanged: if (ready && currentIndex >= 0 && currentIndex < profiles.length)
                                           controller.mirrorLinkProfile = profiles[currentIndex]
                Connections {
                    target: controller
                    onMirrorLinkProfileChanged: mlProfileBox.follow()
                }
                menu: ContextMenu {
                    Repeater {
                        model: mlProfileBox.profiles
                        MenuItem {
                            text: modelData === "phone-like" ? qsTr("Like a certified phone")
                                : modelData === "spec-1.0" ? qsTr("MirrorLink 1.0, as specified")
                                : modelData === "spec-1.1" ? qsTr("MirrorLink 1.1, as specified")
                                : modelData
                        }
                    }
                }
            }

            TextSwitch {
                visible: protocolBox.mirrorLink
                enabled: !controller.running
                automaticCheck: false
                checked: controller.mirrorLinkClaimCertified
                text: qsTr("Report as certified")
                description: qsTr("Tells the car Carfish is certified for driving, so a car that takes "
                                  + "the phone's word keeps the picture while moving. The phone has no "
                                  + "real certification: a car that checks will still hide it. This "
                                  + "lifts a safety lock; you are the one deciding to.")
                onClicked: controller.mirrorLinkClaimCertified = !controller.mirrorLinkClaimCertified
            }

            TextField {
                width: parent.width
                visible: protocolBox.mirrorLink
                enabled: !controller.running
                label: qsTr("Application certificate (optional)")
                placeholderText: qsTr("Application certificate file (optional)")
                text: controller.mirrorLinkCertPath
                onTextChanged: controller.mirrorLinkCertPath = text
                inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
            }

            Label {
                visible: protocolBox.mirrorLink
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: controller.mirrorLinkCertStatus.indexOf("Ready") === 0 ? "#34c759"
                     : controller.mirrorLinkCertStatus !== "" ? "#ff6b5b" : Theme.secondaryColor
                text: controller.mirrorLinkCertStatus !== "" ? controller.mirrorLinkCertStatus
                    : qsTr("For a test head unit set up to trust a certificate of your own: the "
                           + "file is sent as it is when the car asks. A car as it left the "
                           + "factory rejects it.")
            }

            ComboBox {
                id: modeBox
                visible: protocolBox.androidAuto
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
                description: protocolBox.mirrorLink
                             ? qsTr("Start MirrorLink when a USB cable is plugged in, or wireless "
                                    + "Android Auto when a car connects over Bluetooth.")
                             : qsTr("Start Android Auto when a car connects over Bluetooth or USB.")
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
                description: qsTr("Opened when Carfish starts for a car. The car shows whichever player "
                                  + "is playing, or this one when none is.")
                onClicked: pageStack.push(Qt.resolvedUrl("PlayerPickerPage.qml"))
            }

            ValueButton {
                visible: protocolBox.androidAuto
                function summary() {
                    var a = controller.screenAdjust
                    return a.override || a.touch !== 0 ? qsTr("Adjusted") : qsTr("As the car reports")
                }
                label: qsTr("Car screen")
                value: controller.screenCar === "" ? qsTr("No car yet") : summary()
                description: qsTr("Fix a car UI that is cut off, or taps that land beside your finger.")
                onClicked: pageStack.push(Qt.resolvedUrl("CarScreenPage.qml"))
            }

            TextSwitch {
                visible: protocolBox.androidAuto
                enabled: controller.hwEncoderPossible && !controller.running && !controller.hwEncoderTesting
                automaticCheck: false
                checked: controller.hwEncoder
                busy: controller.hwEncoderTesting
                text: qsTr("Hardware video encoder")
                description: !controller.hwEncoderPossible
                             ? qsTr("This phone has no hardware encoder Carfish can use.")
                             : controller.hwEncoderTesting
                               ? qsTr("Trying it…")
                               : (controller.hwEncoderNote !== "" ? controller.hwEncoderNote + " " : "")
                                 + qsTr("The phone's own H.264 encoder makes the car picture: less work "
                                        + "for the processor, a cooler phone. If it gives a car no picture, "
                                        + "Carfish goes back to its own encoder and switches this off; "
                                        + "switching it on again tries it first.")
                onClicked: controller.hwEncoder = !controller.hwEncoder
            }

            TextField {
                width: parent.width
                visible: protocolBox.androidAuto
                enabled: !controller.running
                label: qsTr("Certificate chain (PEM)")
                text: controller.certPath
                onTextChanged: controller.certPath = text
            }

            TextField {
                width: parent.width
                visible: protocolBox.androidAuto
                enabled: !controller.running
                label: qsTr("Private key (PEM)")
                text: controller.keyPath
                onTextChanged: controller.keyPath = text
            }

            Label {
                visible: protocolBox.androidAuto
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
                property var providers: controller.tileProviders
                function indexOf(id) {
                    for (var i = 0; i < providers.length; ++i)
                        if (providers[i].id === id) return i
                    return 0
                }
                // The provider in use; the index only follows it. (Silica
                // sets currentIndex itself while the menu fills, so a
                // binding on it would not hold, and would be read as a choice.)
                readonly property var current: providers[indexOf(controller.tileProvider)]
                property bool ready: false
                function follow() {
                    var i = indexOf(controller.tileProvider)
                    if (currentIndex !== i) currentIndex = i
                }
                label: qsTr("Map")
                description: current.about + " "
                    + (current.night ? qsTr("It has its own night style.") + " " : "")
                    + (current.hiRes ? qsTr("It has double-resolution tiles.") + " " : "")
                    + (current.lookAhead
                    ? qsTr("The car map is loaded ahead along the route.")
                    : qsTr("Its terms don't allow loading the map ahead of the car."))
                Component.onCompleted: { follow(); ready = true }
                onCurrentIndexChanged: if (ready && currentIndex >= 0 && currentIndex < providers.length
                                               && providers[currentIndex].id !== controller.tileProvider)
                                           controller.tileProvider = providers[currentIndex].id
                Connections {
                    target: controller
                    onTileProviderChanged: tileBox.follow()
                }
                menu: ContextMenu {
                    Repeater {
                        model: tileBox.providers
                        MenuItem { text: modelData.name }
                    }
                }
            }

            TextField {
                id: tileKeyField
                width: parent.width
                visible: tileBox.current.needsKey
                label: controller.tileKeyRefused
                       ? qsTr("Key refused; OpenStreetMap is used meanwhile")
                       : controller.tileFallback
                       ? qsTr("API key from %1; OpenStreetMap is used meanwhile").arg(tileBox.current.keySite)
                       : tileBox.current.id === "tomtom"
                       ? qsTr("TomTom API key, the same as under Live traffic")
                       : qsTr("API key (%1)").arg(tileBox.current.keySite)
                placeholderText: qsTr("API key from %1").arg(tileBox.current.keySite)
                inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                Component.onCompleted: text = controller.tileKey
                onTextChanged: if (visible && text !== controller.tileKey) controller.tileKey = text
                Connections {
                    target: controller
                    onTileKeyChanged: if (tileKeyField.text !== controller.tileKey)
                                          tileKeyField.text = controller.tileKey
                }
            }

            TextField {
                width: parent.width
                visible: tileBox.current.id === "custom"
                label: text !== "" && !controller.validTileUrl(text)
                       ? qsTr("Needs https://, {z}, {x} and {y}; OpenStreetMap is used meanwhile")
                       : qsTr("Tile URL ({z}/{x}/{y}, API key in the URL)")
                placeholderText: "https://tile.example.com/{z}/{x}/{y}{r}.png?apikey=…"
                inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                text: controller.tileUrl
                onTextChanged: controller.tileUrl = text
            }

            TextSwitch {
                visible: tileBox.current.hiRes
                         || (tileBox.current.id === "custom" && controller.tileUrl.indexOf("{r}") >= 0)
                text: qsTr("Large, sharp map")
                description: qsTr("Double-resolution tiles: the car map shows the same area with text "
                                  + "and roads twice the size. Downloaded areas stay in normal resolution "
                                  + "and are used when there is no connection.")
                checked: controller.tileHiRes
                onClicked: controller.tileHiRes = checked
            }

            Label {
                visible: tileBox.current.id === "osmscout" && !tileBox.current.installed
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.highlightColor
                text: qsTr("OSM Scout Server isn't installed. Until it is, the map stays empty.")
            }

            ValueButton {
                label: qsTr("Offline maps")
                value: tileStore.summary !== "" ? tileStore.summary : qsTr("None")
                description: qsTr("Areas kept on the phone: the map draws them without a connection.")
                onClicked: pageStack.push(Qt.resolvedUrl("OfflineMapsPage.qml"))
            }

            ComboBox {
                id: routeBox
                readonly property string fossgis: "https://routing.openstreetmap.de/routed-car"
                readonly property bool tomtom: controller.routingUrl === "tomtom"
                property bool custom: controller.routingUrl !== "" && controller.routingUrl !== fossgis && !tomtom
                label: qsTr("Routing")
                // Set from the setting, not bound to it: ComboBox sets
                // currentIndex itself while the menu fills, which would
                // break a binding (and the setting can change on its own,
                // when a TomTom key is added).
                function follow() {
                    var i = custom ? 3 : controller.routingUrl === fossgis ? 2 : tomtom ? 0 : 1
                    if (currentIndex !== i) currentIndex = i
                }
                Component.onCompleted: follow()
                onCustomChanged: follow()
                Connections {
                    target: controller
                    onRoutingUrlChanged: routeBox.follow()
                }
                menu: ContextMenu {
                    MenuItem {
                        text: qsTr("TomTom, with live traffic")
                        onClicked: { routeBox.custom = false; controller.routingUrl = "tomtom" }
                    }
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
                text: routeBox.tomtom
                      ? (controller.trafficKey !== ""
                         ? qsTr("Routes and arrival times follow live traffic, and a faster route is "
                                + "offered when one turns up. Uses the TomTom key under Live traffic.")
                         : qsTr("Needs the TomTom key under Live traffic; until it is set, the OSRM "
                                + "demo server is used."))
                      : qsTr("The OSRM servers are free and shared: they can be slow or limit heavy "
                             + "use, and know nothing about traffic. Any OSRM-compatible server works.")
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

    // A download of an offline area goes on with the screen off. Loaded on
    // its own, so a phone without the keep-alive module still gets the page.
    Loader {
        source: Qt.resolvedUrl("../components/StayAwake.qml")
        onLoaded: item.enabled = Qt.binding(function() { return tileStore.busy })
    }
}
