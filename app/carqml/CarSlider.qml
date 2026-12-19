import QtQuick 2.6
import Sailfish.Silica 1.0

// Silica's Slider for the car screen: its groove, its filled part and its
// handle are GlassItems and get a blank pattern, for the reason given in
// CarSwitch.qml.
Slider {
    id: carSlider
    Component.onCompleted: {
        var parts = [ carSlider._backgroundItem, carSlider._progressBarItem, carSlider._highlightItem ]
        for (var i = 0; i < parts.length; i++)
            if (parts[i] && parts[i].pattern !== undefined) parts[i].pattern = Qt.resolvedUrl("glass-pattern.png")
    }
}
