import QtQuick

// 接続状態の印。色を区別できないテーマでも分かるよう、形でも示す。
// 塗り: つながっている / 半分: レシーバーだけ見えている / 輪: つながっていない
Item {
    id: root

    // 接続の状態: "wired"・"dock"・"receiver"・"dock-away"・"offline"
    property string connection: "offline"

    readonly property bool full: connection === "wired" || connection === "dock"
    readonly property bool half: connection === "receiver"
    readonly property color ink: full ? theme.colors.green : half ? theme.colors.yellow : theme.colors.muted

    implicitWidth: 10
    implicitHeight: 10

    Rectangle {
        anchors.fill: parent
        radius: width / 2
        color: root.full ? root.ink : "transparent"
        border.width: 1.5
        border.color: root.ink
    }

    Item {
        visible: root.half
        width: parent.width / 2
        height: parent.height
        clip: true

        Rectangle {
            width: root.width
            height: root.height
            radius: width / 2
            color: root.ink
        }
    }
}
