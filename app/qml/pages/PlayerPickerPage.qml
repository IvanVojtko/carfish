import QtQuick 2.0
import Sailfish.Silica 1.0

// Pick the music player Carfish opens when Android Auto starts
// (controller.mediaApp). "None" opens nothing; the car still shows and controls
// whichever player is playing.
Page {
    id: page

    property string filter: ""

    function matches(app) {
        return filter === "" || app.name.toLowerCase().indexOf(filter.toLowerCase()) >= 0
    }

    SilicaListView {
        id: list
        anchors.fill: parent
        model: controller.apps

        PullDownMenu {
            MenuItem {
                text: qsTr("Rescan apps")
                onClicked: controller.refreshApps()
            }
        }

        header: Column {
            width: list.width

            PageHeader { title: qsTr("Music player") }

            SearchField {
                width: parent.width
                placeholderText: qsTr("Search apps")
                onTextChanged: page.filter = text
            }

            ListItem {
                visible: page.filter === ""
                contentHeight: visible ? noneCol.height + 2 * Theme.paddingMedium : 0
                highlighted: down || controller.mediaApp === ""
                onClicked: { controller.mediaApp = ""; pageStack.pop() }

                Column {
                    id: noneCol
                    x: Theme.horizontalPageMargin
                    width: parent.width - 2 * x
                    anchors.verticalCenter: parent.verticalCenter

                    Label {
                        width: parent.width
                        text: qsTr("None")
                        color: controller.mediaApp === "" ? Theme.highlightColor : Theme.primaryColor
                    }
                    Label {
                        width: parent.width
                        wrapMode: Text.Wrap
                        font.pixelSize: Theme.fontSizeExtraSmall
                        color: Theme.secondaryColor
                        text: qsTr("Don't open a player. The car shows whatever is playing.")
                    }
                }
            }
        }

        delegate: ListItem {
            visible: page.matches(modelData)
            contentHeight: visible ? Theme.itemSizeSmall : 0
            highlighted: down || modelData.id === controller.mediaApp
            onClicked: { controller.mediaApp = modelData.id; pageStack.pop() }

            Label {
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * x
                anchors.verticalCenter: parent.verticalCenter
                truncationMode: TruncationMode.Fade
                text: modelData.name + (modelData.android ? "  ·  Android" : "")
                color: modelData.id === controller.mediaApp ? Theme.highlightColor : Theme.primaryColor
            }
        }

        VerticalScrollDecorator { }
    }
}
