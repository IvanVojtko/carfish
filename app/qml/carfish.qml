import QtQuick 2.0
import Sailfish.Silica 1.0
import "pages"

ApplicationWindow {
    id: app
    initialPage: Component { MainPage { } }
    cover: Qt.resolvedUrl("cover/CoverPage.qml")
    allowedOrientations: defaultAllowedOrientations

    // A geo: link was opened with Carfish. One with coordinates has gone to
    // the car already; one that only names a place is searched for here.
    Connections {
        target: controller
        onLinkOpened: {
            app.activate()
            if (query === "") {
                Notices.show(controller.running ? qsTr("Sent to the car screen") : qsTr("Kept for the car"),
                             Notice.Short, Notice.Center)
                return
            }
            pageStack.completeAnimation()
            if (pageStack.currentPage && pageStack.currentPage.initialQuery !== undefined)
                pageStack.replace(Qt.resolvedUrl("pages/DestinationPage.qml"), { initialQuery: query },
                                  PageStackAction.Immediate)
            else
                pageStack.push(Qt.resolvedUrl("pages/DestinationPage.qml"), { initialQuery: query },
                               PageStackAction.Immediate)
        }
    }
}
