import QtQuick 2.0
import Sailfish.Silica 1.0

// Choose an area to keep offline: search a country, a region or a town, then
// pick how much detail to download. The outline comes from OpenStreetMap
// (Nominatim); the tiles from the map provider in use.
Page {
    id: page

    property int picked: -1          // index into tileStore.results
    property string pickedName: ""
    property var levels: []

    Component.onDestruction: tileStore.clearSearch()

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width

            PageHeader {
                title: qsTr("Download an area")
                description: tileStore.sourceName
            }

            SearchField {
                id: search
                width: parent.width
                placeholderText: qsTr("Country, region or town")
                EnterKey.iconSource: "image://theme/icon-m-enter-accept"
                EnterKey.onClicked: {
                    page.picked = -1
                    tileStore.search(text)
                    focus = false
                }
            }

            BusyIndicator {
                anchors.horizontalCenter: parent.horizontalCenter
                running: tileStore.searching
                visible: running
                size: BusyIndicatorSize.Medium
            }

            Label {
                visible: text !== "" && !tileStore.searching
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                wrapMode: Text.Wrap
                color: Theme.highlightColor
                text: tileStore.searchError
            }

            // The places found.
            Repeater {
                model: page.picked < 0 ? tileStore.results : []
                BackgroundItem {
                    width: column.width
                    height: placeCol.height + 2 * Theme.paddingMedium
                    onClicked: {
                        page.pickedName = modelData.name
                        page.levels = tileStore.estimate(index)
                        page.picked = index
                    }
                    Column {
                        id: placeCol
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * x
                        anchors.verticalCenter: parent.verticalCenter
                        Label {
                            width: parent.width
                            wrapMode: Text.Wrap
                            maximumLineCount: 2
                            text: modelData.name
                            color: highlighted ? Theme.highlightColor : Theme.primaryColor
                        }
                        Label {
                            width: parent.width
                            font.pixelSize: Theme.fontSizeExtraSmall
                            color: Theme.secondaryColor
                            text: modelData.kind + "  ·  " + modelData.extent
                        }
                    }
                }
            }

            // How much of the picked place to download.
            Column {
                width: parent.width
                visible: page.picked >= 0

                SectionHeader {
                    text: page.pickedName.split(",")[0]
                }

                Repeater {
                    model: page.picked >= 0 ? page.levels : []
                    BackgroundItem {
                        width: column.width
                        height: levelCol.height + 2 * Theme.paddingMedium
                        enabled: modelData.allowed
                        onClicked: {
                            tileStore.download(page.picked, modelData.maxZoom)
                            pageStack.pop()
                        }
                        Column {
                            id: levelCol
                            x: Theme.horizontalPageMargin
                            width: parent.width - 2 * x
                            anchors.verticalCenter: parent.verticalCenter
                            opacity: modelData.allowed ? 1.0 : 0.5
                            Label {
                                width: parent.width
                                text: modelData.title + "  ·  " + qsTr("about %1").arg(modelData.size)
                                color: highlighted ? Theme.highlightColor : Theme.primaryColor
                            }
                            Label {
                                width: parent.width
                                wrapMode: Text.Wrap
                                font.pixelSize: Theme.fontSizeExtraSmall
                                color: Theme.secondaryColor
                                text: modelData.hint + " "
                                      + qsTr("%1 tiles.").arg(Number(modelData.tiles).toLocaleString(Qt.locale(), "f", 0))
                            }
                            Label {
                                visible: text !== ""
                                width: parent.width
                                wrapMode: Text.Wrap
                                font.pixelSize: Theme.fontSizeExtraSmall
                                color: Theme.highlightColor
                                text: modelData.reason
                            }
                        }
                    }
                }

                Item { width: 1; height: Theme.paddingMedium }

                Label {
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * x
                    wrapMode: Text.Wrap
                    font.pixelSize: Theme.fontSizeExtraSmall
                    color: Theme.secondaryColor
                    text: qsTr("Sizes are estimates. Where the detail runs out, the map shows "
                               + "the coarser level enlarged. Use Wi-Fi: the download keeps going "
                               + "with the screen off while Carfish stays open.")
                }

                Item { width: 1; height: Theme.paddingLarge }

                Button {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("Another area")
                    onClicked: page.picked = -1
                }
            }
        }

        VerticalScrollDecorator { }
    }
}
