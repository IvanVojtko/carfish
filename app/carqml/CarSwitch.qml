import QtQuick 2.6
import Sailfish.Silica 1.0

// Silica's TextSwitch for the car screen.
//
// Its glowing dot is a GlassItem, and a GlassItem's default pattern texture
// goes wrong in a frame rendered offscreen, as the car's is: in one quarter
// of the frame every glass item comes out bloated (seen in the emulator and
// on the phone's GPU alike). With a pattern of its own (a blank one) it draws
// the same everywhere. The dot is reached through TextSwitch's _indicator();
// should a Silica update take that away, the switch still works, with the
// default pattern.
TextSwitch {
    id: carSwitch
    Component.onCompleted: {
        var dot = typeof carSwitch._indicator === "function" ? carSwitch._indicator() : null
        if (dot && dot.pattern !== undefined) dot.pattern = Qt.resolvedUrl("glass-pattern.png")
    }
}
