import QtQuick 2.6
import Sailfish.Silica 1.0

// Car-side settings as Silica switches and sliders. Values live on carScreen
// (the Controller saves them): driving side mirrors the layout, the menu bar
// docks at the edge picked here (or by itself), day / night forces a colour
// scheme or follows the car's light sensor.
CarPane {
    id: pane
    title: "Settings"
    // Which build is running, for bug reports from the car.
    description: pane.ok && carScreen.appVersion ? "Carfish " + carScreen.appVersion : ""

    readonly property bool ok: !!pane.car && pane.car.hasCar
    readonly property var lights: pane.car ? pane.car.ledsSrc : null
    // Ambient lights: only when a Bluetooth LED kit (LEDCAR-/LEDBLE-) was
    // found nearby during this session. Static colour, brightness and on/off;
    // the kit reports nothing back, so the controls show the last values set
    // from here.
    readonly property bool haveLights: !!pane.lights && pane.lights.found
    // What routes keep off: carScreen.routeAvoid, "toll,motorway,ferry".
    readonly property string avoid: pane.ok && carScreen.routeAvoid !== undefined ? carScreen.routeAvoid : ""
    function avoids(word) { return ("," + pane.avoid + ",").indexOf("," + word + ",") >= 0 }
    function setAvoid(word, on) {
        var list = pane.avoid.split(",").filter(function(w) { return w !== "" && w !== word })
        if (on) list.push(word)
        carScreen.routeAvoid = list.join(",")
    }
    // TomTom's routing takes these; the public OpenStreetMap servers do not.
    readonly property bool avoidWorks: !!pane.car && !!pane.car.navMap && pane.car.navMap._ttRouting
    function current(key) {
        if (!pane.ok) return ""
        if (key === "side") return carScreen.rightHandDrive ? "rhd" : "lhd"
        if (key === "rail") return carScreen.railSide !== undefined ? carScreen.railSide : "auto"
        if (key === "pos") return carScreen.positionSource !== undefined ? carScreen.positionSource : "auto"
        return carScreen.themeMode
    }
    function pick(key, v) {
        if (!pane.ok) return
        if (key === "side") carScreen.rightHandDrive = (v === "rhd")
        else if (key === "rail") carScreen.railSide = v
        else if (key === "pos") carScreen.positionSource = v
        else carScreen.themeMode = v
    }
    // Whose position the map has: "car", "phone" or "" (none).
    readonly property string posFrom: pane.car && pane.car.navMap && pane.car.navMap.positionFrom !== undefined
                                      ? pane.car.navMap.positionFrom : ""
    // What an automatic choice comes to right now.
    function nowText(key) {
        if (key === "pos") return pane.posFrom === "" ? "no position yet" : "the " + pane.posFrom + "'s"
        if (key === "rail") return pane.car.railSide
        return pane.car.night ? "night" : "day"
    }

    SilicaFlickable {
        id: flick
        anchors.fill: parent
        contentHeight: flow.height + Theme.paddingLarge
        clip: true
        // Wide screens: the layout and the look left, speed and the ambient
        // lights right; narrow ones stack them.
        readonly property bool twoCols: flick.width > Theme.itemSizeHuge * 5
        readonly property real colW: flick.twoCols ? Math.floor(flick.width / 2) : flick.width

        Flow {
            id: flow
            width: flick.width

            Column {
                width: flick.colW
                Repeater {
                    model: [
                        { key: "side", title: "Driving side", name: "opt-",
                          opts: [ { v: "lhd", label: "Left-hand drive",
                                    sub: "The map buttons on the left" },
                                  { v: "rhd", label: "Right-hand drive",
                                    sub: "The map buttons on the right" } ] },
                        // Apart from the driving side: a car may keep its own
                        // controls along one edge, a screen may stand upright.
                        { key: "rail", title: "Menu bar", name: "menubar-",
                          opts: [ { v: "auto", label: "Automatic",
                                    sub: "The driver's side; the bottom on an upright screen" },
                                  { v: "left", label: "Left", sub: "" },
                                  { v: "right", label: "Right", sub: "" },
                                  { v: "top", label: "Top", sub: "" },
                                  { v: "bottom", label: "Bottom", sub: "" } ] },
                        { key: "theme", title: "Day / night", name: "opt-",
                          opts: [ { v: "auto", label: "Automatic",
                                    sub: "Follows the car's light sensor" },
                                  { v: "day", label: "Day", sub: "" },
                                  { v: "night", label: "Night", sub: "" } ] },
                        { key: "pos", title: "GPS position", name: "gps-",
                          opts: [ { v: "auto", label: "Automatic",
                                    sub: "The car's while it agrees with the phone's, else the phone's" },
                                  { v: "car", label: "Always the car's",
                                    sub: "", none: "This car has not sent a position" },
                                  { v: "phone", label: "Always the phone's", sub: "" } ] }
                    ]
                    Column {
                        width: parent.width
                        readonly property var sec: modelData
                        SectionHeader { text: sec.title }
                        Repeater {
                            model: sec.opts
                            CarSwitch {
                                objectName: sec.name + modelData.v
                                automaticCheck: false
                                checked: pane.current(sec.key) === modelData.v
                                text: modelData.label
                                description: modelData.v === "auto" && checked
                                             ? modelData.sub + " (now " + pane.nowText(sec.key) + ")"
                                             : checked && modelData.none && pane.posFrom === ""
                                               ? modelData.none : modelData.sub
                                onClicked: pane.pick(sec.key, modelData.v)
                            }
                        }
                    }
                }
            }

            Column {
                id: lightsCol
                width: flick.colW
                readonly property real margin: Theme.horizontalPageMargin

                // The size of everything on the car screen, against what the
                // car's own density gives. Applied when the finger lifts:
                // the slider is part of what changes size.
                SectionHeader { text: "Size" }
                CarSlider {
                    id: sizeSlider
                    objectName: "uiScale"
                    width: parent.width
                    leftMargin: lightsCol.margin + Theme.paddingLarge
                    rightMargin: lightsCol.margin + Theme.paddingLarge
                    minimumValue: 80; maximumValue: 130; stepSize: 5
                    valueText: Math.round(value) + "%"
                    label: "Text and buttons on this screen"
                    property bool following: false
                    readonly property int shown: pane.ok && carScreen.uiScale !== undefined ? carScreen.uiScale : 100
                    function follow() { following = true; value = shown; following = false }
                    onShownChanged: if (!pressed) follow()
                    Component.onCompleted: follow()
                    onPressedChanged: if (!pressed && pane.ok && Math.round(value) !== shown)
                                          carScreen.uiScale = Math.round(value)
                }

                SectionHeader { text: "Music player" }
                CarSwitch {
                    objectName: "hidePlayer"
                    automaticCheck: false
                    checked: pane.ok && carScreen.hidePlayer === true
                    text: "Hide the music player"
                    description: "The map has the whole screen. The music button shows the player, "
                                 + "a tap on the map hides it."
                    onClicked: if (pane.ok) carScreen.hidePlayer = !checked
                }

                // Some countries enforce limits with a tolerance: how far
                // over a posted limit the speed may go before it turns red.
                SectionHeader { text: "Speed limit" }
                CarSlider {
                    id: toleranceSlider
                    objectName: "speedTolerance"
                    width: parent.width
                    leftMargin: lightsCol.margin + Theme.paddingLarge
                    rightMargin: lightsCol.margin + Theme.paddingLarge
                    minimumValue: 0; maximumValue: 20; stepSize: 1
                    valueText: Math.round(value) > 0 ? "+" + Math.round(value) + " km/h" : "None"
                    label: "Tolerance before the speed turns red"
                    property bool following: false
                    readonly property int shown: pane.ok && carScreen.speedTolerance !== undefined
                                                 ? carScreen.speedTolerance : 0
                    function follow() { following = true; value = shown; following = false }
                    onShownChanged: if (!pressed) follow()
                    Component.onCompleted: follow()
                    onValueChanged: if (!following && pane.ok) carScreen.speedTolerance = Math.round(value)
                }

                // Only with a TomTom key, like the map's traffic button.
                SectionHeader { text: "Live traffic"; visible: slowOnly.visible }
                CarSwitch {
                    id: slowOnly
                    objectName: "trafficSlowOnly"
                    visible: pane.ok && !!carScreen.trafficKey
                    automaticCheck: false
                    checked: pane.ok && carScreen.trafficSlowOnly === true
                    text: "Only slow traffic"
                    description: "Colours only the roads with slow traffic, in orange and red"
                    onClicked: carScreen.trafficSlowOnly = !checked
                }

                SectionHeader { text: "Routes" }
                Repeater {
                    model: [ { word: "toll", label: "Avoid toll roads" },
                             { word: "motorway", label: "Avoid motorways" },
                             { word: "ferry", label: "Avoid ferries" } ]
                    CarSwitch {
                        objectName: "avoid-" + modelData.word
                        automaticCheck: false
                        checked: pane.avoids(modelData.word)
                        text: modelData.label
                        onClicked: pane.setAvoid(modelData.word, !checked)
                    }
                }
                Label {
                    visible: !pane.avoidWorks
                    x: lightsCol.margin
                    width: parent.width - x * 2
                    height: implicitHeight + Theme.paddingMedium
                    wrapMode: Text.Wrap
                    color: palette.secondaryColor
                    font.pixelSize: Theme.fontSizeExtraSmall
                    text: "Needs TomTom routing (the phone's Carfish settings). The public OpenStreetMap "
                          + "routing servers cannot leave these out: with them, routes stay as they are."
                }

                SectionHeader { text: "Ambient lights"; visible: pane.haveLights }
                CarSwitch {
                    objectName: "lightsOn"
                    visible: pane.haveLights
                    automaticCheck: false
                    checked: pane.haveLights && pane.lights.on
                    text: "Lights on"
                    description: !pane.haveLights ? "" : pane.lights.name + " · "
                                 + (pane.lights.state === "connected" ? "connected"
                                    : pane.lights.state === "connecting" ? "connecting…" : "not connected")
                    onClicked: pane.lights.setOn(!pane.lights.on)
                }
                // preset colours: Silica's colour grid, in one row
                Item {
                    visible: pane.haveLights
                    width: parent.width
                    height: swatches.height + Theme.paddingMedium
                    ColorPicker {
                        id: swatches
                        x: lightsCol.margin
                        width: parent.width - lightsCol.margin * 2
                        columns: colors.length
                        colors: [ "#ff0000", "#ff7a00", "#ffd400", "#00e04b", "#00d5ff",
                                  "#0050ff", "#8a2be2", "#ff2d95", "#ffffff" ]
                        onColorClicked: pane.lights.setColor(color)
                    }
                    // the colour that is on
                    Rectangle {
                        readonly property int at: {
                            if (!pane.haveLights) return -1
                            var c = String(pane.lights.color).toLowerCase()
                            for (var i = 0; i < swatches.colors.length; i++)
                                if (swatches.colors[i] === c) return i
                            return -1
                        }
                        visible: at >= 0
                        width: swatches.width / swatches.columns; height: width
                        x: swatches.x + at * width; y: swatches.y
                        color: "transparent"
                        border.width: Math.max(2, Math.round(Theme.paddingSmall / 2))
                        border.color: pane.car ? pane.car.pal.primaryColor : "white"
                    }
                }
                // any hue: drag along the rainbow
                Item {
                    visible: pane.haveLights
                    width: parent.width
                    height: hueSlider.height
                    Item {   // the rainbow, behind the slider's groove
                        x: hueSlider.leftMargin
                        y: Math.round(hueSlider.height * 0.36)
                        width: parent.width - hueSlider.leftMargin - hueSlider.rightMargin
                        height: Theme.paddingSmall
                        opacity: 0.85
                        // QtQuick 2.6 gradients run top to bottom: a tall
                        // strip laid on its side.
                        Rectangle {
                            anchors.centerIn: parent
                            width: parent.height; height: parent.width
                            rotation: -90
                            radius: width / 2
                            gradient: Gradient {
                                GradientStop { position: 0 / 6; color: Qt.hsla(0 / 6, 1, 0.5, 1) }
                                GradientStop { position: 1 / 6; color: Qt.hsla(1 / 6, 1, 0.5, 1) }
                                GradientStop { position: 2 / 6; color: Qt.hsla(2 / 6, 1, 0.5, 1) }
                                GradientStop { position: 3 / 6; color: Qt.hsla(3 / 6, 1, 0.5, 1) }
                                GradientStop { position: 4 / 6; color: Qt.hsla(4 / 6, 1, 0.5, 1) }
                                GradientStop { position: 5 / 6; color: Qt.hsla(5 / 6, 1, 0.5, 1) }
                                GradientStop { position: 6 / 6; color: Qt.hsla(0.999, 1, 0.5, 1) }
                            }
                        }
                    }
                    CarSlider {
                        id: hueSlider
                        width: parent.width
                        leftMargin: lightsCol.margin + Theme.paddingLarge
                        rightMargin: lightsCol.margin + Theme.paddingLarge
                        minimumValue: 0; maximumValue: 0.999
                        label: "Colour"
                        // The slider shows the lights' hue, and sets it when
                        // moved by hand (not when it follows the lights).
                        property bool following: false
                        readonly property real shown: pane.haveLights ? Math.max(0, pane.car.hueOf(pane.lights.color)) : 0
                        function follow() { following = true; value = shown; following = false }
                        onShownChanged: if (!pressed) follow()
                        Component.onCompleted: follow()
                        onValueChanged: if (!following && pane.haveLights) pane.lights.setColor(Qt.hsla(value, 1, 0.5, 1))
                    }
                }
                CarSlider {
                    id: brightSlider
                    visible: pane.haveLights
                    objectName: "brightness"
                    width: parent.width
                    leftMargin: lightsCol.margin + Theme.paddingLarge
                    rightMargin: lightsCol.margin + Theme.paddingLarge
                    minimumValue: 1; maximumValue: 100; stepSize: 1
                    valueText: Math.round(value) + "%"
                    label: "Brightness"
                    property bool following: false
                    readonly property int shown: pane.haveLights ? pane.lights.brightness : 1
                    function follow() { following = true; value = shown; following = false }
                    onShownChanged: if (!pressed) follow()
                    Component.onCompleted: follow()
                    onValueChanged: if (!following && pane.haveLights) pane.lights.setBrightness(Math.round(value))
                }
            }
        }
        VerticalScrollDecorator {}
    }
}
