// stand-in for the theme question (quickui_test); with no themes it asks for no size
import QtQuick

Item {
    required property var bridge
    implicitWidth: bridge.themes.length > 0 ? 300 : 0
    implicitHeight: bridge.themes.length > 0 ? 200 : 0

    Text {
        text: bridge.heading + " " + bridge.description + " " + bridge.acceptLabel + " "
              + bridge.chosen
    }
}
