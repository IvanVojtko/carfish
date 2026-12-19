import QtQuick 2.6
import Sailfish.Silica 1.0

// A row of tabs in a pane's header: plain labels, the current one in the
// highlight colour with a line under it, as in Silica's tab bar.
Row {
    id: tabs
    property var model: []      // [{ k: key, t: title }]
    property string current: ""
    signal picked(string key)

    Repeater {
        model: tabs.model
        BackgroundItem {
            id: tab
            objectName: "tab-" + modelData.k
            readonly property bool on: tabs.current === modelData.k
            width: tabLabel.implicitWidth + Theme.paddingLarge * 2
            height: tabs.height
            _screenMargin: 0
            onClicked: tabs.picked(modelData.k)
            Label {
                id: tabLabel
                anchors.centerIn: parent
                text: modelData.t
                color: tab.on || tab.highlighted ? palette.highlightColor : palette.primaryColor
            }
            Rectangle {
                visible: tab.on
                anchors.horizontalCenter: parent.horizontalCenter
                y: tabLabel.y + tabLabel.height + Theme.paddingSmall
                width: tabLabel.width
                height: Math.max(2, Math.round(Theme.paddingSmall / 3))
                radius: height / 2
                color: palette.highlightColor
            }
        }
    }
}
