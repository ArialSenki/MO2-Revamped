// stand-in for the Instances window: reads what the real one reads (quickui_test)
import QtQuick

Item {
    required property QtObject bridge
    implicitWidth: 400
    implicitHeight: 60

    Text { text: Object.keys(bridge.state).length }
    Text { text: bridge.rows.length }
    Text { text: bridge.currentRow }
    // read as the scene goes, which needs the bridge to be there still
    Component.onDestruction: console.debug(bridge.rows.length, bridge.currentRow)
}
