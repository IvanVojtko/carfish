import QtQuick 2.6
import Sailfish.Silica 1.0

// Dialer: recent calls, contacts (searchable) and Silica's keypad. Tapping an
// entry places a call through the phone; its audio rides the car's Bluetooth
// hands-free. The backend is the "phone" context property (PhoneManager).
CarPane {
    id: pane
    objectName: "PhonePane"
    title: "Phone"

    readonly property var ph: pane.car ? pane.car.phoneSrc : null
    property string tab: "recents"          // recents | contacts | keypad
    property string dialBuffer: ""
    property string contactQuery: ""
    property bool contactKb: false          // the keyboard, for the contact search
    readonly property bool inCall: !!pane.ph && pane.ph.hasCall
    property bool dtmfPad: false            // the keypad, during a call
    onInCallChanged: if (!inCall) dtmfPad = false
    readonly property real rowH: Theme.itemSizeMedium
    // Room for the keypad beside the number, else they stack.
    readonly property bool wide: width > Theme.itemSizeHuge * 4.4
    // Wide and low (a dashboard strip): the contact search's keyboard keeps
    // to the driver's side and the list has the rest (as in SearchPane).
    readonly property bool besideKb: width >= Theme.itemSizeHuge * 7 && height < Theme.itemSizeSmall * 10

    function fmtDur(s) {
        var m = Math.floor(s / 60), sec = s % 60
        return m + ":" + (sec < 10 ? "0" : "") + sec
    }
    function placeCall(number) { if (pane.ph && number) pane.ph.dial(number) }
    function setQuery(q) { pane.contactQuery = q; if (pane.ph) pane.ph.setQuery(q) }
    onVisibleChanged: if (visible && pane.ph) pane.ph.refresh()
    Component.onCompleted: if (pane.ph) pane.ph.refresh()
    onTabChanged: if (tab !== "contacts") contactKb = false

    // A round call button (answer, hang up, mute...).
    Component {
        id: callButton
        MouseArea {
            id: cb
            property string iconSource: ""
            property color tint: pane.car.go
            property bool plain: false      // glass instead of a colour
            property bool lit: false        // a glass button that is switched on
            signal tapped()
            width: Theme.itemSizeLarge; height: width
            onClicked: tapped()
            Rectangle {
                anchors.fill: parent; radius: width / 2
                color: cb.plain ? Theme.rgba(pane.car.pal.primaryColor, cb.pressed ? 0.25 : 0.12)
                                : (cb.pressed ? Qt.darker(cb.tint, 1.2) : cb.tint)
            }
            Icon {
                anchors.centerIn: parent
                width: Theme.iconSizeMedium; height: width
                source: cb.iconSource
                color: cb.plain ? (cb.lit ? palette.highlightColor : palette.primaryColor) : "white"
            }
        }
    }

    // ---- header: the tabs ----
    headerContent.children: [
        CarTabs {
            x: Theme.horizontalPageMargin - Theme.paddingLarge
            height: parent.height
            visible: !pane.inCall
            model: [ { k: "recents", t: "Recent" },
                     { k: "contacts", t: "Contacts" },
                     { k: "keypad", t: "Keypad" } ]
            current: pane.tab
            onPicked: pane.tab = key
        }
    ]

    // ---- contacts search field (contacts tab) ----
    BackgroundItem {
        id: contactSearch
        visible: pane.tab === "contacts" && !pane.inCall
        height: visible ? Theme.itemSizeSmall : 0
        _screenMargin: 0
        onClicked: pane.contactKb = !pane.contactKb
        Icon {
            id: contactSearchIcon
            x: Theme.horizontalPageMargin
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.iconSizeSmallPlus; height: width
            source: "image://theme/icon-m-search"
            highlighted: pane.contactKb || contactSearch.highlighted
        }
        Label {
            anchors { left: contactSearchIcon.right; leftMargin: Theme.paddingMedium
                      right: contactClear.left; verticalCenter: parent.verticalCenter }
            truncationMode: TruncationMode.Fade
            color: pane.contactQuery.length ? palette.primaryColor : palette.secondaryColor
            text: pane.contactQuery.length ? pane.contactQuery : "Search contacts"
        }
        IconButton {
            id: contactClear
            visible: pane.contactQuery.length > 0
            anchors { right: parent.right; rightMargin: Theme.horizontalPageMargin - Theme.paddingMedium
                      verticalCenter: parent.verticalCenter }
            icon.source: "image://theme/icon-m-clear"
            icon.width: Theme.iconSizeMedium * 0.8; icon.height: icon.width
            onClicked: pane.setQuery("")
        }
        Rectangle {
            x: Theme.horizontalPageMargin; width: parent.width - x * 2
            y: parent.height - height
            height: Math.max(1, Math.round(Theme.pixelRatio * 1.5))
            color: Theme.rgba(pane.car.pal.highlightColor, pane.contactKb ? Theme.opacityHigh : Theme.opacityLow)
        }
    }

    // ---- list area (recents / contacts) ----
    SilicaListView {
        id: phoneList
        visible: pane.tab !== "keypad" && !pane.inCall
        readonly property bool kbBeside: contactKeys.visible && pane.besideKb
        x: kbBeside && !pane.car.rhd ? contactKeys.width : 0
        width: parent.width - (kbBeside ? contactKeys.width : 0)
        anchors { top: contactSearch.bottom
                  bottom: contactKeys.visible && !pane.besideKb ? contactKeys.top : parent.bottom }
        clip: true
        model: !pane.ph ? [] : (pane.tab === "recents" ? pane.ph.recents : pane.ph.contacts)

        delegate: ListItem {
            id: entry
            contentHeight: pane.rowH
            _screenMargin: 0
            readonly property bool isRecent: pane.tab === "recents"
            readonly property bool missed: isRecent && modelData.missed === true
            onClicked: pane.placeCall(modelData.number)
            Icon {
                id: entryIcon
                x: Theme.horizontalPageMargin
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.iconSizeSmallPlus; height: width
                source: "image://theme/" + (!entry.isRecent ? "icon-m-contact"
                        : entry.missed ? "icon-m-missed-call"
                        : modelData.incoming ? "icon-m-incoming-call" : "icon-m-outgoing-call")
                color: entry.missed ? pane.car.danger : palette.secondaryColor
            }
            Column {
                anchors { left: entryIcon.right; leftMargin: Theme.paddingLarge
                          right: whenLabel.left; rightMargin: Theme.paddingLarge
                          verticalCenter: parent.verticalCenter }
                Label {
                    width: parent.width
                    truncationMode: TruncationMode.Fade
                    text: modelData.name
                }
                Label {
                    width: parent.width
                    truncationMode: TruncationMode.Fade
                    color: entry.highlighted ? palette.secondaryHighlightColor : palette.secondaryColor
                    font.pixelSize: Theme.fontSizeExtraSmall
                    text: entry.isRecent
                          ? (modelData.missed ? "Missed call"
                             : (modelData.incoming ? "Incoming" : "Outgoing"))
                            + (modelData.known === false ? "" : " · " + modelData.number)
                          : (modelData.label ? modelData.label + " · " : "") + modelData.number
                }
            }
            Label {
                id: whenLabel
                anchors { right: parent.right; rightMargin: Theme.horizontalPageMargin
                          verticalCenter: parent.verticalCenter }
                visible: entry.isRecent
                color: palette.secondaryColor
                font.pixelSize: Theme.fontSizeExtraSmall
                text: entry.isRecent && modelData.whenText ? modelData.whenText : ""
            }
        }
        VerticalScrollDecorator {}
    }
    InfoLabel {
        visible: phoneList.visible && phoneList.count === 0
        x: phoneList.x + Theme.horizontalPageMargin; width: phoneList.width - Theme.horizontalPageMargin * 2
        y: phoneList.y + Math.round((phoneList.height - height) / 2)
        text: pane.tab === "recents" ? "No recent calls" : "No contacts"
    }
    CarKeyboard {
        id: contactKeys
        car: pane.car
        visible: pane.tab === "contacts" && pane.contactKb && !pane.inCall
        x: pane.besideKb && pane.car.rhd ? parent.width - width : 0
        width: pane.besideKb ? Math.min(Math.round(parent.width * 0.56), Theme.itemSizeSmall * 10) : parent.width
        height: pane.besideKb ? parent.height - contactSearch.height
                              : Math.round(Math.min(parent.height * 0.56, Theme.itemSizeSmall * 4.4))
        y: parent.height - height
        actionText: "Done"
        onTyped: pane.setQuery(pane.contactQuery + ch)
        onBackspace: pane.setQuery(pane.contactQuery.slice(0, -1))
        onAccepted: pane.contactKb = false
    }

    // ---- keypad ----
    Item {
        id: dialer
        visible: pane.tab === "keypad" && !pane.inCall
        anchors.fill: parent
        // What the number and the call button need, beside or above the keys.
        readonly property real sideW: pane.wide ? width - keys.width : width
        readonly property real fit: pane.wide ? Math.min(1, height / keys.implicitHeight)
                                              : Math.min(1, (height - Theme.itemSizeLarge * 2 - Theme.paddingLarge)
                                                            / keys.implicitHeight)

        Item {
            id: dialSide
            width: dialer.sideW
            height: pane.wide ? parent.height : Theme.itemSizeLarge
            Label {
                id: dialNumber
                anchors { left: parent.left; right: parent.right
                          leftMargin: Theme.horizontalPageMargin; rightMargin: Theme.horizontalPageMargin }
                y: pane.wide ? Math.round(parent.height * 0.22) : Math.round((parent.height - height) / 2)
                horizontalAlignment: Text.AlignHCenter
                truncationMode: TruncationMode.Fade
                color: pane.dialBuffer.length ? palette.primaryColor : palette.secondaryColor
                font.pixelSize: pane.dialBuffer.length > 12 ? Theme.fontSizeExtraLarge : Theme.fontSizeHuge
                font.family: Theme.fontFamilyHeading
                text: pane.dialBuffer.length ? pane.dialBuffer : "Number"
            }
        }
        Keypad {
            id: keys
            objectName: "dialKeys"
            width: Math.min(parent.width, Theme.itemSizeHuge * 3)
            x: pane.wide ? parent.width - width : Math.round((parent.width - width) / 2)
            y: pane.wide ? Math.round((parent.height - height * scale) / 2) : dialSide.height
            scale: dialer.fit
            transformOrigin: Item.Top
            // No vibration on the phone for a tap on the car's screen.
            on_FeedbackEffectChanged: if (_feedbackEffect) _feedbackEffect = null
            onClicked: {
                pane.dialBuffer += number
                if (pane.ph && pane.ph.hasCall) pane.ph.sendDtmf(number)
            }
        }
        // call, and backspace beside it
        Row {
            id: dialActions
            spacing: Theme.paddingLarge * 2
            x: pane.wide ? Math.round((dialSide.width - width) / 2) : Math.round((parent.width - width) / 2)
            y: pane.wide ? Math.round(parent.height * 0.56)
                         : keys.y + keys.implicitHeight * dialer.fit + Theme.paddingMedium
            Item { width: Theme.itemSizeLarge; height: width }   // balances the backspace
            Loader {
                sourceComponent: callButton
                onLoaded: {
                    item.iconSource = "image://theme/icon-l-answer"
                    item.tapped.connect(function() { pane.placeCall(pane.dialBuffer) })
                }
            }
            IconButton {
                width: Theme.itemSizeLarge; height: width
                opacity: pane.dialBuffer.length > 0 ? 1 : 0
                enabled: pane.dialBuffer.length > 0
                icon.source: "image://theme/icon-m-backspace-keypad"
                onClicked: pane.dialBuffer = pane.dialBuffer.slice(0, -1)
                onPressAndHold: pane.dialBuffer = ""
            }
        }
    }

    // ---- a call: who, how long, and the buttons ----
    Item {
        id: callView
        visible: pane.inCall
        anchors.fill: parent
        // The keypad beside who is calling, or (no room) in their place.
        readonly property bool split: pane.dtmfPad && pane.wide
        readonly property bool stacked: pane.dtmfPad && !pane.wide

        Column {
            id: callInfo
            x: callView.split ? 0 : Math.round((parent.width - width) / 2)
            width: callView.split ? parent.width - callKeys.width : parent.width * 0.8
            y: callView.stacked ? parent.height - height - Theme.paddingLarge
                                : Math.round((parent.height - height) / 2) - Theme.paddingLarge
            spacing: Theme.paddingSmall
            Label {
                width: parent.width; horizontalAlignment: Text.AlignHCenter
                visible: !callView.stacked
                truncationMode: TruncationMode.Fade
                font.pixelSize: Theme.fontSizeHuge
                font.family: Theme.fontFamilyHeading
                text: pane.ph ? (pane.ph.callName || pane.ph.callNumber) : ""
            }
            Label {
                width: parent.width; horizontalAlignment: Text.AlignHCenter
                visible: !callView.stacked && !!pane.ph && pane.ph.callName.length > 0
                color: palette.secondaryColor
                text: pane.ph ? pane.ph.callNumber : ""
            }
            Label {
                width: parent.width; horizontalAlignment: Text.AlignHCenter
                color: palette.highlightColor
                font.pixelSize: Theme.fontSizeLarge
                text: !pane.ph ? "" : (pane.ph.connected ? pane.fmtDur(pane.ph.callDuration)
                                                         : pane.ph.callStatus)
            }
            Item { width: 1; height: Theme.paddingLarge }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: Theme.paddingLarge * 2
                // incoming: answer + decline; otherwise mute + keypad + hang up
                Loader {
                    id: answerBtn
                    visible: !!pane.ph && pane.ph.incoming
                    sourceComponent: callButton
                    onLoaded: {
                        item.iconSource = "image://theme/icon-l-answer"
                        item.tapped.connect(function() { if (pane.ph) pane.ph.answer() })
                    }
                }
                Loader {
                    id: muteBtn
                    visible: !!pane.ph && !pane.ph.incoming
                    sourceComponent: callButton
                    onLoaded: {
                        item.plain = true
                        item.iconSource = "image://theme/icon-m-mic-mute"
                        item.tapped.connect(function() { if (pane.ph) pane.ph.toggleMute() })
                    }
                    Binding { target: muteBtn.item; property: "lit"; value: !!pane.ph && pane.ph.muted }
                }
                Loader {
                    id: padBtn
                    visible: !!pane.ph && !pane.ph.incoming
                    sourceComponent: callButton
                    onLoaded: {
                        item.plain = true
                        item.iconSource = "image://theme/icon-m-dialpad"
                        item.tapped.connect(function() { pane.dtmfPad = !pane.dtmfPad })
                    }
                    Binding { target: padBtn.item; property: "lit"; value: pane.dtmfPad }
                }
                Loader {
                    sourceComponent: callButton
                    onLoaded: {
                        item.tint = pane.car.danger
                        item.iconSource = "image://theme/icon-l-reject"
                        item.tapped.connect(function() { if (pane.ph) pane.ph.hangup() })
                    }
                }
            }
        }
        // The keypad during a call sends its tones (menus, voicemail).
        Keypad {
            id: callKeys
            visible: pane.dtmfPad
            width: Math.min(parent.width, Theme.itemSizeHuge * 3)
            x: callView.split ? parent.width - width : Math.round((parent.width - width) / 2)
            y: callView.split ? Math.round((parent.height - height * scale) / 2) : Theme.paddingMedium
            scale: Math.min(1, (callView.split ? parent.height
                                               : parent.height - callInfo.height - Theme.paddingLarge * 3) / implicitHeight)
            transformOrigin: Item.Top
            vanityDialNumbersVisible: false
            on_FeedbackEffectChanged: if (_feedbackEffect) _feedbackEffect = null
            onClicked: if (pane.ph) pane.ph.sendDtmf(number)
        }
    }
}
