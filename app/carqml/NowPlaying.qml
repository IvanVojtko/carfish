import QtQuick 2.6
import Sailfish.Silica 1.0

// "Now playing": a panel docked beside the map. A tall column in landscape
// (the cover on top, fading into the panel, then the title, the progress and
// the buttons); in portrait, and as the bar under a full-screen map, a strip
// with the cover as a square at its start.
Item {
    id: panel
    objectName: "nowPlaying"
    property var car
    readonly property var player: panel.car ? panel.car.mediaSrc : null
    readonly property bool has: !!panel.car && panel.car.hasMedia
    readonly property bool strip: width > height * 1.4
    // The slim bar under a full-screen map has no room for the progress line.
    readonly property bool slim: strip && height < Theme.itemSizeExtraLarge
    // A strip too narrow for the title beside the buttons (an upright
    // screen): the title gets the whole width beside the cover and the
    // buttons go under it. CarMain makes that strip higher (stripStacked).
    readonly property bool stacked: strip && !slim && !!panel.car && panel.car.stripStacked
    // Where the title starts: beside the cover (strip) or at the margin.
    readonly property real infoX: panel.strip ? art.x + art.width + panel.m : panel.m
    readonly property real m: Theme.paddingLarge
    // Real playback position from the MPRIS backend (0..1); 0 when no player
    // or the player reports no track length.
    readonly property real progress: has ? Math.max(0, Math.min(1, player.progress)) : 0
    readonly property string artUrl: has && player.artUrl ? String(player.artUrl) : ""
    readonly property string artSrc: artUrl.indexOf("file:") === 0 || artUrl.indexOf("http") === 0 ? artUrl : ""
    readonly property bool hasArt: artImg.status === Image.Ready
    readonly property bool canQueue: has && !!player.hasTrackList
    // The player can jump within the track: the progress line is a slider.
    readonly property bool canSeek: has && !!player.canSeek && player.duration > 0

    // column: where the progress line sits, above the times and the buttons
    readonly property real lineY: controls.y - Theme.paddingLarge - times.height - Theme.paddingMedium

    function fmtTime(s) {
        s = Math.max(0, Math.round(s))
        var mnt = Math.floor(s / 60), sec = s % 60
        return mnt + ":" + (sec < 10 ? "0" : "") + sec
    }
    function openQueue() {
        if (!panel.canQueue) return
        panel.player.refreshQueue(); panel.car.showQueue = true
    }

    clip: true

    Rectangle {
        anchors.fill: parent
        color: panel.car ? panel.car.glassDocked : "black"
    }
    // A hairline where the panel meets the map.
    Rectangle {
        color: panel.car ? panel.car.hairline : "transparent"
        x: panel.strip || (panel.car && !panel.car.rhd) ? 0 : parent.width - width
        width: panel.strip ? parent.width : Math.max(1, Math.round(Theme.pixelRatio))
        height: panel.strip ? Math.max(1, Math.round(Theme.pixelRatio)) : parent.height
    }

    // Under a full-screen map, tapping the bar (anywhere but the buttons,
    // which sit on top) returns to the split view.
    MouseArea {
        anchors.fill: parent
        onClicked: if (panel.car.mapExpanded) panel.car.mapExpanded = false
    }

    // --- the cover: the panel's top (column) or a square (strip) ---
    Item {
        id: art
        x: panel.strip ? panel.m : 0
        y: panel.strip ? Math.round((panel.height - height) / 2) : 0
        width: panel.strip ? panel.height - Theme.paddingMedium * 2 : panel.width
        height: panel.strip ? width : Math.round(Math.min(panel.width, panel.height * 0.5))
        clip: true
        // No cover: a wash of the ambience colour with a note.
        Rectangle {
            anchors.fill: parent
            visible: !panel.hasArt
            gradient: Gradient {
                GradientStop { position: 0.0; color: Theme.rgba(panel.car.pal.highlightBackgroundColor, panel.has ? 0.45 : 0.15) }
                GradientStop { position: 1.0; color: Theme.rgba(panel.car.pal.highlightBackgroundColor, panel.has ? 0.15 : 0.05) }
            }
            Icon {
                anchors.centerIn: parent
                width: Math.min(parent.width, parent.height) * 0.5; height: width
                source: "image://theme/icon-l-music"
                highlighted: panel.has
                opacity: panel.has ? 1 : Theme.opacityLow
            }
        }
        Image {
            id: artImg
            anchors.fill: parent
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            source: panel.artSrc
            visible: status === Image.Ready
        }
        // column: the cover fades into the panel towards the title
        Rectangle {
            visible: !panel.strip
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            height: parent.height * 0.4
            gradient: Gradient {
                GradientStop { position: 0.0; color: Theme.rgba(panel.car.pal.overlayBackgroundColor, 0.0) }
                GradientStop { position: 1.0; color: Theme.rgba(panel.car.pal.overlayBackgroundColor, 0.93) }
            }
        }
        // Tap the cover to open the play queue (track list) of the current
        // player, so a passenger can jump to any song in it. Only players
        // that can list their queue (MPRIS TrackList); the Android Spotify
        // app can't, through Jolla's bridge.
        MouseArea {
            anchors.fill: parent
            enabled: panel.canQueue && !panel.car.mapExpanded
            onClicked: panel.openQueue()
        }
    }
    // The queue button, in a corner of the cover.
    CarRoundButton {
        car: panel.car
        visible: panel.canQueue && !panel.strip
        x: panel.width - width - Theme.paddingMedium; y: Theme.paddingMedium
        icon.source: "image://theme/icon-m-menu"
        onClicked: panel.openQueue()
    }

    // --- the buttons: a wide play / pause with previous and next ---
    Item {
        id: controls
        visible: panel.has // nothing to control without a music player
        readonly property real btnH: panel.strip ? Math.min(Theme.itemSizeSmall, panel.height - Theme.paddingMedium * 2)
                                                 : Theme.itemSizeSmall
        // A narrow bar (an upright screen) leaves the title more room.
        readonly property bool tight: panel.strip && !panel.stacked && panel.width < Theme.itemSizeHuge * 4.5
        readonly property real skipW: tight ? Theme.itemSizeExtraSmall : Theme.itemSizeSmall
        readonly property real pillW: panel.strip ? Theme.itemSizeMedium * (tight ? 1.0 : 1.3)
                                                  : Math.round((panel.width - panel.m * 2) * 0.44)
        width: panel.strip ? pillW + skipW * 2 + Theme.paddingSmall * 2 : panel.width - panel.m * 2
        height: btnH
        x: panel.stacked ? panel.infoX + Math.round((panel.width - panel.infoX - panel.m - width) / 2)
                         : (panel.strip ? panel.width - width - panel.m : panel.m)
        y: panel.stacked ? panel.height - height - Theme.paddingMedium
                         : (panel.strip ? Math.round((panel.height - height) / 2) : panel.height - height - panel.m)
        // strip: previous, play, next; column: play, previous, next
        // (play nearest the map)
        MouseArea {
            id: playPill
            objectName: "playPause"
            x: panel.strip ? controls.skipW + Theme.paddingSmall : 0
            width: controls.pillW; height: controls.btnH
            readonly property bool down: pressed && containsMouse
            onClicked: panel.player.playPause()
            Rectangle {
                anchors.fill: parent; radius: height / 2
                color: Theme.rgba(panel.car.pal.highlightBackgroundColor, playPill.down ? 0.5 : 0.3)
            }
            Icon {
                anchors.centerIn: parent
                width: Theme.iconSizeMedium * 0.8; height: width
                source: "image://theme/icon-m-simple-" + (panel.car.playing ? "pause" : "play")
                highlighted: true
            }
        }
        Repeater {
            model: [ "previous", "next" ]
            IconButton {
                width: controls.skipW; height: controls.btnH
                x: panel.strip ? (index === 0 ? 0 : controls.width - width)
                               : playPill.width + (controls.width - playPill.width) * (index === 0 ? 0.28 : 0.76) - width / 2
                icon.source: "image://theme/icon-m-simple-" + modelData
                icon.width: Theme.iconSizeMedium * 0.8; icon.height: icon.width
                onClicked: if (modelData === "next") panel.player.next(); else panel.player.previous()
            }
        }
    }

    // --- progress: a thin line with the played part in the highlight colour ---
    Item {
        id: progressLine
        visible: panel.has && !panel.slim
        x: panel.strip ? info.x : panel.m
        width: panel.strip ? info.width : panel.width - panel.m * 2
        height: Theme.paddingLarge
        y: panel.strip ? info.y + info.height : panel.lineY
        Rectangle {
            visible: !panel.canSeek
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width; height: Math.max(2, Math.round(Theme.paddingSmall / 3)); radius: height / 2
            color: Theme.rgba(panel.car.pal.primaryColor, 0.25)
        }
        Rectangle {
            visible: !panel.canSeek
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width * panel.progress; height: Math.max(2, Math.round(Theme.paddingSmall / 2)); radius: height / 2
            color: panel.car.hl
        }
        GlassItem {
            visible: !panel.canSeek
            x: parent.width * panel.progress - width / 2
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.itemSizeExtraSmall; height: width
            radius: 0.14; falloffRadius: 0.17
            color: panel.car.hl
            cache: false
            pattern: Qt.resolvedUrl("glass-pattern.png")  // see CarSwitch.qml
        }
    }
    // A player that can seek: Silica's slider on the same line. It follows
    // the playback position, and a drag jumps there when the finger lifts.
    CarSlider {
        id: seekSlider
        objectName: "seek"
        visible: progressLine.visible && panel.canSeek
        x: progressLine.x - leftMargin; width: progressLine.width + leftMargin + rightMargin
        y: Math.round(progressLine.y + (progressLine.height - height) / 2)
        leftMargin: Theme.paddingMedium; rightMargin: Theme.paddingMedium
        minimumValue: 0
        maximumValue: panel.canSeek ? panel.player.duration : 1
        color: panel.car ? panel.car.hl : Theme.lightPrimaryColor
        property bool following: false
        property real dragged: -1
        readonly property real shown: panel.has ? Math.max(0, Math.min(maximumValue, panel.player.position)) : 0
        function follow() { following = true; value = shown; following = false }
        onShownChanged: if (!pressed) follow()
        onMaximumValueChanged: if (!pressed) follow()
        Component.onCompleted: follow()
        onValueChanged: if (!following && pressed) dragged = value
        onCanceled: dragged = -1
        onPressedChanged: {
            if (pressed) { dragged = value; return }
            // value is final here: the slider settles it before this
            if (dragged >= 0 && panel.canSeek) panel.player.seek(value)
            dragged = -1
        }
    }
    // position and length, under the line (column only)
    Item {
        id: times
        visible: panel.has && !panel.strip && panel.player.duration > 0
        x: panel.m; width: panel.width - panel.m * 2
        y: controls.y - height - Theme.paddingMedium
        height: visible ? Theme.fontSizeExtraSmall * 1.3 : 0
        Label {
            color: palette.secondaryColor; font.pixelSize: Theme.fontSizeExtraSmall
            // while the slider is held: where it would jump to
            text: !panel.has ? "" : panel.fmtTime(seekSlider.pressed && panel.canSeek ? seekSlider.value
                                                                                     : panel.player.position)
        }
        Label {
            anchors.right: parent.right
            color: palette.secondaryColor; font.pixelSize: Theme.fontSizeExtraSmall
            text: panel.has ? panel.fmtTime(panel.player.duration) : ""
        }
    }

    // --- title / artist ---
    Column {
        id: info
        visible: panel.has
        x: panel.infoX
        width: panel.strip && !panel.stacked ? controls.x - x - panel.m : panel.width - x - panel.m
        y: panel.stacked ? Theme.paddingMedium
           : panel.strip ? Math.round((panel.height - height - (panel.has && !panel.slim ? Theme.paddingLarge : 0)) / 2)
                         : panel.lineY - height - Theme.paddingSmall
        Label {
            width: parent.width
            truncationMode: TruncationMode.Fade
            font.pixelSize: panel.strip ? Theme.fontSizeMedium : Theme.fontSizeLarge
            font.family: Theme.fontFamilyHeading
            text: panel.has ? (panel.player.title ? panel.player.title : "Unknown track") : ""
        }
        Label {
            width: parent.width
            truncationMode: TruncationMode.Fade
            color: palette.secondaryColor
            font.pixelSize: panel.strip ? Theme.fontSizeExtraSmall : Theme.fontSizeSmall
            text: panel.has ? ((panel.player.artist || "") + (panel.player.album ? " · " + panel.player.album : "")) : ""
        }
    }

    // Without a music player the panel stays empty but for this line.
    Label {
        visible: !panel.has
        x: panel.strip ? art.x + art.width + panel.m : panel.m
        width: panel.width - x - panel.m
        y: panel.strip ? Math.round((panel.height - height) / 2) : art.height + Theme.paddingLarge
        horizontalAlignment: panel.strip ? Text.AlignLeft : Text.AlignHCenter
        wrapMode: Text.Wrap
        color: palette.secondaryHighlightColor
        font.pixelSize: panel.strip ? Theme.fontSizeMedium : Theme.fontSizeLarge
        font.family: Theme.fontFamilyHeading
        text: qsTr("No music player open")
    }
}
