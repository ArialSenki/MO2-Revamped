// a view that loads images from both providers (quickui_test)
import QtQuick

Rectangle {
    required property string iconSource
    color: "red"
    implicitWidth: 40
    implicitHeight: 20

    Image {
        source: iconSource
    }
    Image {
        source: "image://fluentglyph/e710/ff0000"
        sourceSize.width: 12
        sourceSize.height: 12
    }
}
