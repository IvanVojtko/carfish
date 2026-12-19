import QtQuick 2.6
import Sailfish.Silica 1.0

// What floats over the map, laid out in the part of it no panel covers: round
// buttons in a column at the driver's edge (traffic, compass, search, zoom),
// beside them the search field or the turn and trip cards, and the speed at
// the far bottom corner. All glass: the scheme's overlay colour, see-through.
Item {
    id: chrome
    property var car
    readonly property var map: chrome.car ? chrome.car.navMap : null
    readonly property bool nav: chrome.car ? chrome.car.navigating : false
    readonly property bool mirrored: chrome.car ? chrome.car.rhd : false
    // The trip card had to go above the speed chip (a narrow map): CarMain
    // then keeps the car in the gap between the turn card and the trip card.
    readonly property bool tripStacked: tripCard.visible && tripCard.stacked

    readonly property real gap: Math.round(Theme.paddingLarge * 0.75)
    // The map credit runs along the bottom, at the far side. Where a card
    // could reach it (a narrow map), what sits at the bottom keeps clear.
    readonly property real bottomGap: chrome.gap + (width < Theme.itemSizeHuge * 5 ? Theme.paddingLarge : 0)
    readonly property real btn: Theme.itemSizeExtraSmall
    readonly property real cardRadius: Theme.paddingMedium
    // The button column, and the cards beside it.
    readonly property real colX: chrome.mirrored ? width - chrome.gap - chrome.btn : chrome.gap
    readonly property real cardMaxW: width - chrome.btn - chrome.gap * 3
    function cardX(w) {
        return chrome.mirrored ? width - chrome.gap * 2 - chrome.btn - w : chrome.gap * 2 + chrome.btn
    }
    // Canvas drawings are painted in car pixels and scaled back, so they stay
    // sharp whatever the UI's scale.
    readonly property real k: chrome.car ? chrome.car.carScale : 1

    // One lane arrow (TileMap.nextLanes shapes) into a w x h lane icon: a
    // stem from the bottom centre that bends the way the lane goes.
    function drawLaneArrow(ctx, w, h, shape, col) {
        var lw = Math.max(2, w * 0.13), hd = w * 0.3
        var cx = w * 0.5, by = h * 0.97
        var pts
        switch (shape) {
        case 2: pts = [[cx, by], [cx, h * 0.55], [w * 0.2, h * 0.16]]; break           // slight left
        case 3: pts = [[cx, by], [cx, h * 0.55], [w * 0.8, h * 0.16]]; break           // slight right
        case 4: pts = [[cx, by], [cx, h * 0.42], [w * 0.06, h * 0.42]]; break          // left
        case 5: pts = [[cx, by], [cx, h * 0.42], [w * 0.94, h * 0.42]]; break          // right
        case 6: pts = [[cx, by], [cx, h * 0.34], [w * 0.1, h * 0.7]]; break            // sharp left
        case 7: pts = [[cx, by], [cx, h * 0.34], [w * 0.9, h * 0.7]]; break            // sharp right
        case 8: pts = [[w * 0.7, by], [w * 0.7, h * 0.2], [w * 0.26, h * 0.2], [w * 0.26, h * 0.62]]; break // u-turn left
        case 9: pts = [[w * 0.3, by], [w * 0.3, h * 0.2], [w * 0.74, h * 0.2], [w * 0.74, h * 0.62]]; break // u-turn right
        default: pts = [[cx, by], [cx, h * 0.05]]                                      // straight / none
        }
        var n = pts.length, ax = pts[n - 1][0], ay = pts[n - 1][1]
        var ang = Math.atan2(ay - pts[n - 2][1], ax - pts[n - 2][0])
        // stop the stem short of the tip so the head stays sharp
        var sx = ax - Math.cos(ang) * hd * 0.8, sy = ay - Math.sin(ang) * hd * 0.8
        ctx.strokeStyle = col; ctx.fillStyle = col
        ctx.lineWidth = lw; ctx.lineCap = "round"; ctx.lineJoin = "round"
        ctx.beginPath(); ctx.moveTo(pts[0][0], pts[0][1])
        for (var i = 1; i < n - 1; i++) ctx.lineTo(pts[i][0], pts[i][1])
        ctx.lineTo(sx, sy); ctx.stroke()
        ctx.beginPath(); ctx.moveTo(ax, ay)
        ctx.lineTo(ax - Math.cos(ang - 0.6) * hd, ay - Math.sin(ang - 0.6) * hd)
        ctx.lineTo(ax - Math.cos(ang + 0.6) * hd, ay - Math.sin(ang + 0.6) * hd)
        ctx.closePath(); ctx.fill()
    }

    // A roundabout (TileMap.nextRoundabout) into a w x h icon: the way in from
    // the bottom, the part of the ring that is driven and the exit's arrow in
    // `col`, the rest of the ring in `dim`. The exit's number goes in the
    // middle (a Label over the canvas).
    function drawRoundabout(ctx, w, h, rb, col, dim) {
        var deg = Math.PI / 180
        var cx = w / 2, cy = h * 0.46, r = Math.min(w, h) * 0.27
        var lw = Math.max(2, w * 0.1)
        // Where the exit leaves, clockwise from straight ahead. Going back
        // the way one came leaves just before the way in is reached again.
        var th = rb.angle
        if (Math.abs(th) > 150) th = rb.cw ? 150 : -150
        ctx.lineCap = "round"; ctx.lineJoin = "round"
        ctx.strokeStyle = dim; ctx.lineWidth = lw * 0.55
        ctx.beginPath(); ctx.arc(cx, cy, r, 0, 2 * Math.PI); ctx.stroke()
        ctx.strokeStyle = col; ctx.fillStyle = col; ctx.lineWidth = lw
        // the way in, then round the ring: anticlockwise in right-hand
        // traffic (by the right side first), clockwise in left-hand traffic
        ctx.beginPath(); ctx.moveTo(cx, h * 0.98); ctx.lineTo(cx, cy + r); ctx.stroke()
        ctx.beginPath()
        if (rb.cw) ctx.arc(cx, cy, r, 90 * deg, (th - 90 + 360) * deg, false)
        else ctx.arc(cx, cy, r, 90 * deg, (th - 90) * deg, true)
        ctx.stroke()
        // out of the ring, with the arrow head
        var sx = Math.sin(th * deg), sy = -Math.cos(th * deg), hd = w * 0.2
        var tip = r + Math.min(w / 2 - r, h * 0.46 - r) * 0.98
        ctx.beginPath(); ctx.moveTo(cx + sx * r, cy + sy * r)
        ctx.lineTo(cx + sx * (tip - hd * 0.7), cy + sy * (tip - hd * 0.7)); ctx.stroke()
        var ax = cx + sx * tip, ay = cy + sy * tip, ang = Math.atan2(sy, sx)
        ctx.beginPath(); ctx.moveTo(ax, ay)
        ctx.lineTo(ax - Math.cos(ang - 0.6) * hd, ay - Math.sin(ang - 0.6) * hd)
        ctx.lineTo(ax - Math.cos(ang + 0.6) * hd, ay - Math.sin(ang + 0.6) * hd)
        ctx.closePath(); ctx.fill()
    }

    // QtLocation RouteManeuver.Direction -> the arrow shapes of drawLaneArrow.
    function directionShape(dir) {
        // 0 none, 1 forward, 2 bear right, 3 light right, 4 right, 5 hard right,
        // 6/7 U-turn, 8 hard left, 9 left, 10 light left, 11 bear left
        var shapes = [ 1, 1, 3, 3, 5, 7, 0, 0, 6, 4, 2, 2 ]
        var sh = dir >= 0 && dir < shapes.length ? shapes[dir] : 1
        // A U-turn goes across the oncoming lane.
        return sh === 0 ? (chrome.mirrored ? 9 : 8) : sh
    }

    // --------------------------------------------------------- map buttons
    Column {
        id: mapButtons
        x: chrome.colX; y: chrome.gap
        spacing: Theme.paddingMedium

        // traffic toggle: shown only when a TomTom key is configured.
        // Flips the live traffic overlay on/off; the Controller persists it.
        CarRoundButton {
            car: chrome.car
            visible: !!chrome.car && chrome.car.hasCar && carScreen.trafficKey !== ""
            active: visible && carScreen.trafficEnabled
            icon.source: "image://theme/icon-m-traffic"
            onClicked: carScreen.trafficEnabled = !carScreen.trafficEnabled
        }
        // compass: steps the map through north-up, heading-up (rotates with
        // the car) and 3D (heading-up, laid back); the needle points to north
        // on screen.
        MouseArea {
            id: compassBtn
            visible: chrome.map !== null
            width: chrome.btn; height: width
            readonly property bool down: pressed && containsMouse
            readonly property real mapRot: (chrome.map && chrome.map.headingUp) ? -chrome.map._dispHeading : 0
            readonly property bool tilted: chrome.map !== null && chrome.map._tilted
            onClicked: if (chrome.car.hasCar) {
                if (!carScreen.mapHeadingUp) carScreen.mapHeadingUp = true
                else if (carScreen.mapTilt === false) carScreen.mapTilt = true
                else { carScreen.mapTilt = false; carScreen.mapHeadingUp = false }
            }
            Rectangle {
                anchors.fill: parent; radius: width / 2
                color: compassBtn.down ? Qt.tint(chrome.car.glass, chrome.car.wash) : chrome.car.glass
                border.width: chrome.car ? chrome.car.edgeW : 0; border.color: chrome.car ? chrome.car.glassEdge : "transparent"
            }
            Label {
                visible: compassBtn.tilted
                anchors.horizontalCenter: parent.horizontalCenter
                y: parent.height * 0.56
                font.pixelSize: Theme.fontSizeTiny; font.bold: true
                text: "3D"
            }
            Item {
                id: compassFace
                anchors.centerIn: parent
                anchors.verticalCenterOffset: compassBtn.tilted ? -parent.height * 0.14 : 0
                width: parent.width * 0.6; height: width
                scale: compassBtn.tilted ? 0.7 : 1
                rotation: compassBtn.mapRot
                Behavior on rotation { RotationAnimation { duration: 220; direction: RotationAnimation.Shortest } }
                Canvas {
                    width: Math.round(parent.width * chrome.k); height: width
                    scale: 1 / chrome.k; transformOrigin: Item.TopLeft
                    renderStrategy: Canvas.Immediate; renderTarget: Canvas.Image; antialiasing: true
                    property color north: chrome.car.hl
                    property color south: chrome.car.pal.secondaryColor
                    onNorthChanged: requestPaint()
                    onSouthChanged: requestPaint()
                    onWidthChanged: requestPaint()
                    onPaint: {
                        var ctx = getContext("2d"); ctx.reset()
                        var w = width, h = height, cx = w / 2, cy = h / 2
                        ctx.beginPath(); ctx.moveTo(cx, h * 0.04); ctx.lineTo(w * 0.68, cy); ctx.lineTo(w * 0.32, cy)
                        ctx.closePath(); ctx.fillStyle = north; ctx.fill()
                        ctx.beginPath(); ctx.moveTo(cx, h * 0.96); ctx.lineTo(w * 0.68, cy); ctx.lineTo(w * 0.32, cy)
                        ctx.closePath(); ctx.fillStyle = south; ctx.fill()
                    }
                }
            }
        }
        CarRoundButton {
            car: chrome.car
            visible: !chrome.nav // the trip card has its own search button
            icon.source: "image://theme/icon-m-search"
            onClicked: chrome.car.openSearch()
        }
    }

    // zoom: a pill of + and - at the bottom of the button column.
    Rectangle {
        id: zoomPill
        visible: chrome.map !== null
        x: chrome.colX
        y: chrome.height - height - chrome.bottomGap
        width: chrome.btn; height: width * 2; radius: width / 2
        color: chrome.car ? chrome.car.glass : "transparent"
        border.width: chrome.car ? chrome.car.edgeW : 0; border.color: chrome.car ? chrome.car.glassEdge : "transparent"
        Repeater {
            model: 2
            MouseArea {
                id: zoomArea
                y: index * zoomPill.width
                width: zoomPill.width; height: width
                readonly property color ink: pressed && containsMouse ? chrome.car.hl : chrome.car.pal.primaryColor
                onClicked: if (chrome.map) chrome.map.zoomBy(index === 0 ? 1 : -1)
                Rectangle {
                    anchors.centerIn: parent
                    width: Theme.iconSizeSmall; height: Math.max(2, Math.round(Theme.paddingSmall / 2))
                    radius: height / 2; color: zoomArea.ink
                }
                Rectangle {
                    visible: index === 0
                    anchors.centerIn: parent
                    height: Theme.iconSizeSmall; width: Math.max(2, Math.round(Theme.paddingSmall / 2))
                    radius: width / 2; color: zoomArea.ink
                }
            }
        }
        Rectangle { // divider
            anchors.centerIn: parent
            width: parent.width * 0.5; height: Math.max(1, Math.round(Theme.pixelRatio))
            color: chrome.car ? chrome.car.hairline : "transparent"
        }
    }

    // ------------------------------------------------- "Where to?" field
    // Shown when not navigating, beside the buttons.
    MouseArea {
        id: searchField
        objectName: "whereTo"
        visible: !chrome.nav
        width: Math.min(chrome.cardMaxW, Theme.buttonWidthLarge)
        height: chrome.btn
        x: chrome.cardX(width); y: chrome.gap
        onClicked: chrome.car.openSearch()
        Rectangle {
            anchors.fill: parent; radius: height / 2
            color: searchField.pressed ? Qt.tint(chrome.car.glass, chrome.car.wash) : chrome.car.glass
            border.width: chrome.car ? chrome.car.edgeW : 0; border.color: chrome.car ? chrome.car.glassEdge : "transparent"
        }
        Icon {
            id: searchIcon
            x: Theme.paddingLarge
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.iconSizeSmallPlus; height: width
            source: "image://theme/icon-m-search"
            color: palette.secondaryColor
        }
        Label {
            anchors { left: searchIcon.right; leftMargin: Theme.paddingMedium
                      right: parent.right; rightMargin: Theme.paddingLarge
                      verticalCenter: parent.verticalCenter }
            color: palette.secondaryColor
            truncationMode: TruncationMode.Fade
            text: "Where to?"
        }
    }

    // ------------------------------------------------------------- speed
    // The speed chip (bottom, far side): the posted limit as a road sign and
    // the live GPS speed beside it, on one glass chip. Hidden until there is
    // a valid fix; without a known limit it holds the speed alone.
    Rectangle {
        id: speedChip
        visible: chrome.map !== null && chrome.map.speedKmh >= 0
        readonly property bool hasLimit: chrome.map !== null && chrome.map.speedLimit > 0
        // A country default for the road type (no limit tagged on the road):
        // likely right, but not a posted sign.
        readonly property bool inferred: chrome.map !== null && chrome.map.speedLimitInferred
        // How far over the limit counts as speeding (car Settings screen).
        readonly property int tolerance: chrome.car && chrome.car.hasCar && carScreen.speedTolerance !== undefined
                                         ? carScreen.speedTolerance : 0
        // Over the posted limit (plus the tolerance): the chip turns red.
        readonly property bool speeding: hasLimit && !inferred
                                         && chrome.map.speedKmh > chrome.map.speedLimit + tolerance
        readonly property real inset: Theme.paddingSmall
        height: Math.round(Theme.itemSizeMedium * 0.9)
        width: inset + (hasLimit ? limitSign.width + Theme.paddingMedium : Theme.paddingMedium)
               + speedText.width + Theme.paddingLarge
        radius: Theme.paddingLarge
        x: chrome.mirrored ? chrome.gap : chrome.width - width - chrome.gap
        y: chrome.height - height - chrome.gap - Theme.paddingLarge // clear of the map credit
        color: speeding ? chrome.car.danger : chrome.car.glass
        border.width: chrome.car ? chrome.car.edgeW : 0
        border.color: speeding || !chrome.car ? "transparent" : chrome.car.glassEdge

        // A European-style round sign, white with a red ring, in every
        // ambience; the white rim keeps it whole on the red chip.
        Rectangle {
            id: limitSign
            visible: speedChip.hasLimit
            x: speedChip.inset
            anchors.verticalCenter: parent.verticalCenter
            width: parent.height - speedChip.inset * 2; height: width; radius: width / 2
            color: "white"
            // An inferred limit gets a thinner, paler ring.
            opacity: speedChip.inferred ? 0.85 : 1
            Rectangle {
                anchors.fill: parent
                anchors.margins: Math.max(1, Math.round(parent.width * 0.03))
                radius: width / 2
                color: "white"
                border.width: Math.round(width * (speedChip.inferred ? 0.07 : 0.13))
                border.color: speedChip.inferred ? "#e8908a" : chrome.car.danger
            }
            Text {
                anchors.centerIn: parent
                text: chrome.map ? chrome.map.speedLimit : ""
                color: speedChip.inferred ? "#555" : "#111"
                font.family: Theme.fontFamilyHeading; font.bold: true
                font.pixelSize: Math.round(limitSign.width * (text.length > 2 ? 0.36 : 0.44))
            }
        }
        Item {
            id: speedText
            // Wide enough for three digits, so the chip keeps its size.
            width: Math.max(Theme.itemSizeExtraSmall, speedNumber.implicitWidth)
            height: parent.height
            x: speedChip.inset + (speedChip.hasLimit ? limitSign.width + Theme.paddingMedium : Theme.paddingMedium)
            Label {
                id: speedNumber
                anchors.horizontalCenter: parent.horizontalCenter
                y: Math.round(parent.height * 0.08)
                text: chrome.map ? chrome.map.speedKmh : 0
                color: speedChip.speeding ? "white" : palette.primaryColor
                font.pixelSize: Theme.fontSizeLarge
                font.family: Theme.fontFamilyHeading; font.bold: true
            }
            Label {
                anchors.horizontalCenter: parent.horizontalCenter
                y: Math.round(parent.height * 0.6)
                text: "km/h"
                color: speedChip.speeding ? "white" : palette.secondaryColor
                font.pixelSize: Theme.fontSizeExtraSmall
            }
        }
    }

    // --------------------------------------------------------- turn card
    // Shown when navigating: Silica's direction arrow and the distance in the
    // highlight colour, and the street to turn onto.
    Rectangle {
        id: turnCard
        visible: chrome.nav
        x: chrome.cardX(width); y: chrome.gap
        width: Math.min(chrome.cardMaxW,
                        Math.max(Theme.buttonWidthMedium,
                                 turnText.x + Math.max(turnDist.implicitWidth, turnStreet.implicitWidth) + Theme.paddingLarge,
                                 laneRow.width + Theme.paddingLarge * 2))
        height: baseH + laneH
        radius: chrome.cardRadius
        color: chrome.car ? chrome.car.glass : "transparent"
        border.width: chrome.car ? chrome.car.edgeW : 0; border.color: chrome.car ? chrome.car.glassEdge : "transparent"
        // The arrow + distance + street part; the lane row (when the route
        // knows the lanes) sits above it.
        readonly property real baseH: Theme.itemSizeLarge
        readonly property var lanes: chrome.map ? chrome.map.nextLanes : []
        // Worth showing only when it tells the driver something: two or
        // more lanes, not all of them right for this maneuver.
        readonly property bool showLanes: {
            if (!lanes || lanes.length < 2) return false
            for (var i = 0; i < lanes.length; i++) {
                var on = false
                for (var j = 0; j < lanes[i].length; j++) if (lanes[i][j].hl) on = true
                if (!on) return true
            }
            return false
        }
        readonly property real laneH: showLanes ? Theme.itemSizeExtraSmall : 0
        // "Turn right onto Main Street" -> "Main Street"; the arrow says the rest.
        readonly property string instr: chrome.map ? (chrome.map.nextInstruction || chrome.map.summary) : ""
        readonly property string street: {
            // a motorway exit names itself: "Exit 8 · Airport"
            if (chrome.map && chrome.map.nextRoad && chrome.map.nextInstruction)
                return chrome.map.nextRoad
            var m = /\b(?:onto|on|into|toward|towards)\s+(.+)$/.exec(instr)
            return m ? m[1] : instr
        }

        Row {
            id: laneRow
            visible: turnCard.showLanes
            anchors.horizontalCenter: parent.horizontalCenter
            y: Math.round((turnCard.laneH - height) / 2)
            spacing: Theme.paddingMedium
            Repeater {
                model: turnCard.showLanes ? turnCard.lanes : []
                Item {
                    width: Math.round(turnCard.laneH * 0.5); height: Math.round(turnCard.laneH * 0.62)
                    Canvas {
                        width: Math.round(parent.width * chrome.k); height: Math.round(parent.height * chrome.k)
                        scale: 1 / chrome.k; transformOrigin: Item.TopLeft
                        renderStrategy: Canvas.Immediate; renderTarget: Canvas.Image; antialiasing: true
                        property var arrows: modelData
                        property color on: chrome.car.hl
                        property color off: Theme.rgba(chrome.car.pal.primaryColor, 0.35)
                        onArrowsChanged: requestPaint()
                        onOnChanged: requestPaint()
                        onWidthChanged: requestPaint()
                        onPaint: {
                            var ctx = getContext("2d"); ctx.reset()
                            // dimmed arrows first, the lane's route arrow on top
                            for (var pass = 0; pass < 2; pass++)
                                for (var j = 0; j < arrows.length; j++)
                                    if (!!arrows[j].hl === (pass === 1))
                                        chrome.drawLaneArrow(ctx, width, height, arrows[j].shape,
                                                             arrows[j].hl ? on : off)
                        }
                    }
                }
            }
        }
        Rectangle {   // hairline between the lanes and the turn
            visible: turnCard.showLanes
            x: Theme.paddingLarge; width: parent.width - x * 2
            y: turnCard.laneH - height; height: Math.max(1, Math.round(Theme.pixelRatio))
            color: chrome.car ? chrome.car.hairline : "transparent"
        }
        Item {
            id: turnArrow
            x: Theme.paddingLarge
            y: turnCard.laneH + (turnCard.baseH - height) / 2
            // A roundabout is drawn as one, with the exit to take.
            readonly property var roundabout: chrome.map && chrome.map.nextRoundabout ? chrome.map.nextRoundabout : null
            width: Math.round(Theme.iconSizeLarge * (roundabout ? 0.94 : 0.72))
            height: Math.round(Theme.iconSizeLarge * (roundabout ? 0.94 : 0.86))
            Canvas {
                width: Math.round(parent.width * chrome.k); height: Math.round(parent.height * chrome.k)
                scale: 1 / chrome.k; transformOrigin: Item.TopLeft
                renderStrategy: Canvas.Immediate; renderTarget: Canvas.Image; antialiasing: true
                property int shape: chrome.directionShape(chrome.map ? chrome.map.maneuverDir : 1)
                property var ring: turnArrow.roundabout
                property color ink: chrome.car.hl
                property color faint: Theme.rgba(chrome.car.pal.primaryColor, 0.3)
                onShapeChanged: requestPaint()
                onRingChanged: requestPaint()
                onInkChanged: requestPaint()
                onFaintChanged: requestPaint()
                onWidthChanged: requestPaint()
                onHeightChanged: requestPaint()
                onPaint: {
                    var ctx = getContext("2d"); ctx.reset()
                    if (ring) chrome.drawRoundabout(ctx, width, height, ring, ink, faint)
                    else chrome.drawLaneArrow(ctx, width, height, shape, ink)
                }
            }
            Label {   // which exit
                visible: !!turnArrow.roundabout && turnArrow.roundabout.exit > 0
                x: Math.round((parent.width - width) / 2)
                y: Math.round(parent.height * 0.46 - height / 2)
                font.pixelSize: Theme.fontSizeExtraSmall; font.bold: true
                text: turnArrow.roundabout ? turnArrow.roundabout.exit : ""
            }
        }
        Column {
            id: turnText
            x: turnArrow.x + turnArrow.width + Theme.paddingLarge
            y: turnCard.laneH + (turnCard.baseH - height) / 2
            width: turnCard.width - x - Theme.paddingLarge
            Label {
                id: turnDist
                color: palette.highlightColor
                font.pixelSize: Theme.fontSizeExtraLarge
                height: Math.round(implicitHeight * 0.86) // tighter to the street name
                text: chrome.map ? chrome.map.nextDistance : ""
            }
            Label {
                id: turnStreet
                width: parent.width
                truncationMode: TruncationMode.Fade
                font.pixelSize: Theme.fontSizeMedium
                text: turnCard.street
            }
        }
    }

    // --------------------------------------------------------- trip card
    // Shown when navigating: the time left in the highlight colour, then
    // "distance · arrival · battery", and a row of route buttons.
    Rectangle {
        id: tripCard
        visible: chrome.nav
        x: chrome.cardX(width)
        // Beside the speed chip when both fit along the bottom (most
        // screens); on a narrow map the card sits above the chip instead.
        readonly property real natural: Math.max(tripBtns.width + Theme.paddingMedium * 2,
                                                 tripInfo.width + Theme.paddingLarge * 2)
        readonly property bool stacked: speedChip.visible
                                        && natural > chrome.cardMaxW - speedChip.width - chrome.gap
        y: stacked ? speedChip.y - height - Theme.paddingMedium
                   : chrome.height - height - chrome.bottomGap
        width: Math.min(chrome.cardMaxW, natural)
        height: tripInfo.height + tripBtns.height + Theme.paddingMedium * 2
        radius: chrome.cardRadius
        color: chrome.car ? chrome.car.glass : "transparent"
        border.width: chrome.car ? chrome.car.edgeW : 0; border.color: chrome.car ? chrome.car.glassEdge : "transparent"
        // Traffic delay on the rest of the route (TomTom routing): the
        // time left turns amber from 3 minutes of it, red from 10.
        readonly property int delayMin: chrome.map && chrome.map.trafficDelayS
                                        ? Math.round(chrome.map.trafficDelayS / 60) : 0
        readonly property color timeColor: delayMin >= 10 ? chrome.car.danger
                                           : (delayMin >= 3 ? chrome.car.caution : chrome.car.hl)
        Column {
            id: tripInfo
            x: Theme.paddingLarge; y: Theme.paddingMedium
            Row {
                spacing: Theme.paddingMedium
                Label {
                    id: tripTime
                    color: tripCard.timeColor
                    font.pixelSize: Theme.fontSizeExtraLarge
                    height: Math.round(implicitHeight * 0.88)
                    // remaining travel time, from the live summary ("12 km · 18 min")
                    text: {
                        if (!chrome.map || !chrome.map.summary) return "--"
                        var p = chrome.map.summary.split("·")
                        return p.length > 1 ? p[1].trim() : chrome.map.summary
                    }
                }
                Label {
                    visible: tripCard.delayMin >= 1
                    anchors.baseline: tripTime.baseline
                    color: tripCard.timeColor
                    font.pixelSize: Theme.fontSizeSmall
                    text: tripCard.delayMin + " min delay"
                }
            }
            Row {
                spacing: Theme.paddingSmall
                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    color: palette.secondaryColor
                    font.pixelSize: Theme.fontSizeSmall
                    text: {
                        if (!chrome.map) return ""
                        var p = chrome.map.summary ? chrome.map.summary.split("·") : []
                        var dist = p.length > 0 ? p[0].trim() : ""
                        return dist + (chrome.map.etaText ? "  ·  " + chrome.map.etaText : "")
                               + (battRow.visible ? "  ·" : "")
                    }
                }
                // battery charge at arrival (electric cars, when the head
                // unit reports the car's energy).
                Row {
                    id: battRow
                    visible: !!chrome.map && chrome.map.evArrivalPct >= 0
                    anchors.verticalCenter: parent.verticalCenter
                    readonly property int pct: chrome.map ? chrome.map.evArrivalPct : 0
                    readonly property color ink: pct <= 10 ? chrome.car.danger
                                                 : (pct <= 20 ? chrome.car.caution : chrome.car.pal.secondaryColor)
                    spacing: Theme.paddingSmall
                    Item {   // an upright battery, filled from the bottom
                        id: battGlyph
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.round(Theme.fontSizeSmall * 0.5); height: Math.round(Theme.fontSizeSmall * 0.9)
                        readonly property real line: Math.max(1.5, Theme.paddingSmall / 3)
                        Rectangle {
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: parent.width * 0.4; height: battGlyph.line * 1.5
                            color: battRow.ink
                        }
                        Rectangle {
                            id: battBody
                            y: battGlyph.line * 1.5; width: parent.width; height: parent.height - y
                            radius: battGlyph.line
                            color: "transparent"
                            border.width: battGlyph.line; border.color: battRow.ink
                        }
                        Rectangle {
                            readonly property real room: battBody.height - battGlyph.line * 4
                            x: battGlyph.line * 2; width: parent.width - x * 2
                            height: Math.max(battGlyph.line, room * Math.max(0, Math.min(1, battRow.pct / 100)))
                            y: battBody.y + battBody.height - battGlyph.line * 2 - height
                            color: battRow.ink
                        }
                    }
                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        color: battRow.ink
                        font.pixelSize: Theme.fontSizeSmall
                        text: battRow.pct + "%"
                    }
                }
            }
        }
        Row {
            id: tripBtns
            x: Theme.paddingMedium
            y: tripInfo.y + tripInfo.height
            Repeater {
                // end the route, add a stop / change it, find chargers
                model: [ "clear", "search", "charging" ]
                IconButton {
                    width: Theme.itemSizeSmall; height: Theme.itemSizeExtraSmall
                    icon.source: "image://theme/icon-m-" + modelData
                    icon.width: Theme.iconSizeMedium * 0.8; icon.height: icon.width
                    onClicked: {
                        if (modelData === "clear") { if (chrome.map) chrome.map.clearRoute() }
                        else if (modelData === "search") chrome.car.openSearch()
                        else chrome.car.openChargers()
                    }
                }
            }
        }
    }

    // What stacks above the trip card: one line each, the height of a button.
    readonly property real noteH: Theme.itemSizeExtraSmall

    // Low battery at arrival (EV, <= 10%): a red note above the trip card
    // that opens nearby charging stations.
    MouseArea {
        id: lowBattCard
        readonly property int pct: chrome.map ? chrome.map.evArrivalPct : -1
        visible: chrome.nav && pct >= 0 && pct <= 10 && !(chrome.map && chrome.map.finalDest)
        x: chrome.mirrored ? tripCard.x + tripCard.width - width : tripCard.x
        y: tripCard.y - height - Theme.paddingMedium
        height: chrome.noteH
        width: Math.min(chrome.cardMaxW, lowBattRow.width + Theme.paddingLarge * 2)
        onClicked: chrome.car.openChargers()
        Rectangle {
            anchors.fill: parent; radius: chrome.cardRadius
            color: lowBattCard.pressed ? Qt.darker(chrome.car.danger, 1.15) : chrome.car.danger
        }
        Row {
            id: lowBattRow
            anchors.centerIn: parent
            spacing: Theme.paddingSmall
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.iconSizeSmallPlus; height: width
                source: "image://theme/icon-m-charging"
                color: "white"
            }
            Label {
                anchors.verticalCenter: parent.verticalCenter
                color: "white"; font.pixelSize: Theme.fontSizeSmall
                text: "Arriving with " + lowBattCard.pct + "%  ·  Find chargers"
            }
        }
    }

    // A faster route turned up (TomTom routing): a tap takes it, the cross
    // turns it down. It goes away by itself before its turn-off; the bar
    // along its foot runs down until then, like a Silica remorse timer.
    MouseArea {
        id: fasterCard
        readonly property var offer: chrome.map ? chrome.map.fasterRoute : null
        property real remain: 1
        onOfferChanged: {
            fasterTimer.stop()
            if (offer) {
                remain = 1
                fasterTimer.duration = Math.max(1000, offer.until - Date.now())
                fasterTimer.start()
            }
        }
        NumberAnimation { id: fasterTimer; target: fasterCard; property: "remain"; from: 1; to: 0 }
        visible: chrome.nav && !!offer
        x: chrome.mirrored ? tripCard.x + tripCard.width - width : tripCard.x
        y: (lowBattCard.visible ? lowBattCard.y : (stopCard.visible ? stopCard.y : tripCard.y))
           - height - Theme.paddingMedium
        height: chrome.noteH
        width: Math.min(chrome.cardMaxW, fasterRow.width + Theme.paddingLarge + height)
        onClicked: chrome.map.takeFasterRoute()
        Rectangle {
            anchors.fill: parent; radius: chrome.cardRadius
            color: fasterCard.pressed ? Qt.tint(chrome.car.glass, chrome.car.wash) : chrome.car.glass
            border.width: chrome.car ? chrome.car.edgeW : 0; border.color: chrome.car ? chrome.car.glassEdge : "transparent"
        }
        Row {
            id: fasterRow
            x: Theme.paddingLarge
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.paddingSmall
            Label {
                color: palette.highlightColor; font.pixelSize: Theme.fontSizeSmall
                text: "Faster route"
            }
            Label {
                font.pixelSize: Theme.fontSizeSmall
                text: "·  saves " + (fasterCard.offer ? Math.max(1, Math.round(fasterCard.offer.saveS / 60)) : 0) + " min"
            }
        }
        IconButton {
            anchors.right: parent.right
            width: parent.height; height: parent.height
            icon.source: "image://theme/icon-m-cancel"
            icon.width: Theme.iconSizeSmallPlus; icon.height: icon.width
            onClicked: chrome.map.dismissFasterRoute()
        }
        Rectangle {
            x: chrome.cardRadius; y: parent.height - height
            width: (parent.width - chrome.cardRadius * 2) * fasterCard.remain
            height: Math.max(2, Math.round(Theme.paddingSmall / 2))
            radius: height / 2
            color: chrome.car ? chrome.car.hl : "transparent"
        }
    }

    // Heading to a charging stop: say where the trip continues afterwards.
    Rectangle {
        id: stopCard
        visible: chrome.nav && chrome.map !== null && !!chrome.map.finalDest
        x: chrome.mirrored ? tripCard.x + tripCard.width - width : tripCard.x
        y: tripCard.y - height - Theme.paddingMedium
        height: chrome.noteH
        width: Math.min(chrome.cardMaxW, stopRow.width + Theme.paddingLarge * 2)
        radius: chrome.cardRadius
        color: chrome.car ? chrome.car.glass : "transparent"
        border.width: chrome.car ? chrome.car.edgeW : 0; border.color: chrome.car ? chrome.car.glassEdge : "transparent"
        Row {
            id: stopRow
            anchors.centerIn: parent
            spacing: Theme.paddingSmall
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.iconSizeSmallPlus; height: width
                source: "image://theme/icon-m-charging"
                highlighted: true
            }
            Label {
                anchors.verticalCenter: parent.verticalCenter
                font.pixelSize: Theme.fontSizeSmall
                text: "Charging stop  ·  then "
                      + (chrome.map && chrome.map.finalDest ? chrome.car.splitLabel(chrome.map.finalDest.label).title : "")
            }
        }
    }

    // After a charging stop: one tap continues to the original destination.
    MouseArea {
        id: resumeCard
        visible: !chrome.nav && chrome.map !== null && !!chrome.map.resumeDest
        x: chrome.cardX(width)
        y: chrome.height - height - chrome.bottomGap
        height: Theme.itemSizeLarge
        width: Math.min(chrome.cardMaxW, resumeText.width + Theme.paddingLarge * 2 + height)
        onClicked: chrome.map.resumeTrip()
        Rectangle {
            anchors.fill: parent; radius: chrome.cardRadius
            color: resumeCard.pressed ? Qt.tint(chrome.car.glass, chrome.car.wash) : chrome.car.glass
            border.width: chrome.car ? chrome.car.edgeW : 0; border.color: chrome.car ? chrome.car.glassEdge : "transparent"
        }
        Column {
            id: resumeText
            x: Theme.paddingLarge
            anchors.verticalCenter: parent.verticalCenter
            Label {
                color: palette.highlightColor
                text: "Continue to " + (chrome.map && chrome.map.resumeDest
                                        ? chrome.car.splitLabel(chrome.map.resumeDest.label).title : "")
            }
            Label {
                color: palette.secondaryColor; font.pixelSize: Theme.fontSizeExtraSmall
                text: "After charging · tap to start"
            }
        }
        IconButton {   // dismiss
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            width: parent.height; height: parent.height
            icon.source: "image://theme/icon-m-cancel"
            icon.width: Theme.iconSizeSmallPlus; icon.height: icon.width
            onClicked: chrome.map.resumeDest = null
        }
    }
}
