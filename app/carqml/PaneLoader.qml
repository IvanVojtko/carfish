import QtQuick 2.6

// Builds its pane the first time it is shown and keeps it afterwards, so the
// car screen starts with only the map, and a pane keeps its state (the phone
// tab, a half-typed number) while another one is open.
Loader {
    id: loader
    property bool shown: false
    property bool _wanted: false
    onShownChanged: if (shown) _wanted = true
    Component.onCompleted: if (shown) _wanted = true
    active: _wanted
    visible: shown
}
