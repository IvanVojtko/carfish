import QtQuick 2.0
import Sailfish.Silica 1.0

// Map areas kept on the phone (tileStore): the car map draws them from
// storage, with no connection. Each area belongs to the map provider it was
// downloaded from and shows only while that provider is the map.
Page {
    id: page

    // The list is synced row by row: a download reports progress twice a
    // second, and resetting the model would close an open menu each time.
    ListModel { id: rows }
    function row(r) {
        return { rid: r.id, name: r.name, provider: r.provider, detail: r.detail,
                 progress: r.progress, sizeText: r.size, phase: r.state,
                 problem: r.error, current: r.current }
    }
    function sync() {
        var r = tileStore.regions
        var same = r.length === rows.count
        for (var i = 0; same && i < r.length; ++i)
            same = rows.get(i).rid === r[i].id
        if (!same) {
            rows.clear()
            for (i = 0; i < r.length; ++i) rows.append(row(r[i]))
        } else {
            for (i = 0; i < r.length; ++i) rows.set(i, row(r[i]))
        }
    }
    Component.onCompleted: sync()
    Connections {
        target: tileStore
        onRegionsChanged: page.sync()
    }

    function statusText(m) {
        var pct = Math.floor(m.progress * 100) + " %"
        if (m.phase === "downloading") return qsTr("Downloading, %1, %2").arg(pct).arg(m.sizeText)
        if (m.phase === "queued") return qsTr("Waiting")
        if (m.phase === "deleting") return qsTr("Deleting")
        if (m.phase === "paused") return qsTr("Paused at %1").arg(pct)
        if (m.phase === "error") return qsTr("Stopped at %1").arg(pct)
        return m.detail + ", " + m.sizeText
    }

    SilicaListView {
        id: list
        anchors.fill: parent
        model: rows

        PullDownMenu {
            MenuItem {
                text: qsTr("Download an area")
                enabled: tileStore.downloadAllowed
                onClicked: pageStack.push(Qt.resolvedUrl("OfflineAreaPage.qml"))
            }
        }

        header: Column {
            width: list.width
            spacing: Theme.paddingMedium

            PageHeader {
                title: qsTr("Offline maps")
                description: tileStore.sourceName
            }
            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                color: tileStore.downloadAllowed ? Theme.secondaryHighlightColor : Theme.highlightColor
                text: tileStore.downloadNote
            }
            Label {
                visible: !tileStore.downloadAllowed
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeExtraSmall
                color: Theme.secondaryColor
                text: qsTr("Areas can be downloaded from your own tile server (Custom tile "
                           + "server), from basemap.at for Austria, and up to 100 MB from "
                           + "Stadia Maps. For whole countries with no connection at all, "
                           + "choose OSM Scout Server as the map. What you drive through "
                           + "stays cached either way (up to 1 GB).")
            }
            Item { width: 1; height: Theme.paddingSmall }
        }

        delegate: ListItem {
            id: item
            contentHeight: col.height + 2 * Theme.paddingMedium
            opacity: model.current ? 1.0 : 0.6

            menu: ContextMenu {
                MenuItem {
                    visible: model.phase === "downloading" || model.phase === "queued"
                    text: qsTr("Pause")
                    onClicked: tileStore.pause(model.rid)
                }
                MenuItem {
                    visible: model.phase === "paused" || model.phase === "error"
                    text: qsTr("Resume")
                    onClicked: tileStore.resume(model.rid)
                }
                MenuItem {
                    visible: model.phase === "complete" && model.current && tileStore.downloadAllowed
                    text: qsTr("Download again (update)")
                    onClicked: tileStore.refresh(model.rid)
                }
                MenuItem {
                    visible: model.phase !== "deleting"
                    text: qsTr("Delete")
                    onClicked: {
                        var id = model.rid
                        item.remorseAction(qsTr("Deleting"), function() { tileStore.remove(id) })
                    }
                }
            }

            Column {
                id: col
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                anchors.verticalCenter: parent.verticalCenter

                Label {
                    width: parent.width
                    truncationMode: TruncationMode.Fade
                    text: model.name
                    color: item.highlighted ? Theme.highlightColor : Theme.primaryColor
                }
                Label {
                    width: parent.width
                    truncationMode: TruncationMode.Fade
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: page.statusText(model) + (model.current ? "" : "  ·  " + model.provider)
                }
                Label {
                    visible: text !== ""
                    width: parent.width
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.highlightColor
                    text: model.problem
                }
                ProgressBar {
                    visible: model.phase === "downloading" || model.phase === "queued"
                    width: parent.width
                    leftMargin: 0; rightMargin: 0
                    minimumValue: 0; maximumValue: 1
                    value: model.progress
                }
            }
        }

        ViewPlaceholder {
            enabled: rows.count === 0
            text: qsTr("No offline areas")
            hintText: tileStore.downloadAllowed ? qsTr("Pull down to download one")
                                                : qsTr("Not available with this map")
        }

        VerticalScrollDecorator { }
    }
}
