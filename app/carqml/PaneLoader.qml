import QtQuick 2.6

// Builds its pane the first time it is shown and keeps it afterwards, so the
// car screen starts with only the map, and a pane keeps its state (the phone
// tab, a half-typed number) while another one is open.
//
// It waits until it has a size: a pane built while the scene is still 0 x 0
// (before CarScreen lays it out) came up with its content missing and stayed
// that way.
Loader {
    id: loader
    property bool shown: false
    property bool _wanted: false
    function _check() { if (loader.shown && loader.width > 0 && loader.height > 0) loader._wanted = true }
    onShownChanged: _check()
    onWidthChanged: _check()
    onHeightChanged: _check()
    Component.onCompleted: _check()
    active: _wanted
    visible: shown
}
