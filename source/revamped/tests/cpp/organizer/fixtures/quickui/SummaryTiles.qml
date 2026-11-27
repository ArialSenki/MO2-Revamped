// stand-in for the summary row (quickui_test)
import QtQuick

Item {
    required property var bridge
    implicitWidth: 400
    implicitHeight: 60

    Row {
        Repeater {
            model: bridge.tiles
            Rectangle {
                width: 20
                height: 20
                color: "gray"
            }
        }
    }
}
