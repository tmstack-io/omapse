import QtQuick

// オンとオフの切り替え。Materialのスイッチは影と塗りをシェーダーで描き、
// ソフトウェア描画では形が崩れるので、矩形だけで描く。
// 色の違いが小さいテーマでも分かるように、つまみの位置と塗りの有無で状態を示す。
Rectangle {
    id: root

    property bool checked: false
    // 押されたとき。checkedは呼び出し側が設定から与えるので、ここでは変えない。
    signal toggled(bool checked)

    readonly property color line: Qt.tint(theme.background, theme.light ? "#50000000" : "#50ffffff")

    implicitWidth: 40
    implicitHeight: 22
    radius: Math.min(theme.radius, height / 2)
    color: checked ? theme.accent : "transparent"
    border.width: checked ? 0 : 1
    border.color: line

    Rectangle {
        width: 14
        height: 14
        radius: Math.min(theme.radius, width / 2)
        color: root.checked ? theme.accentForeground : theme.colors.muted
        anchors.verticalCenter: parent.verticalCenter
        anchors.left: root.checked ? undefined : parent.left
        anchors.right: root.checked ? parent.right : undefined
        anchors.margins: 4
    }

    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        onClicked: root.toggled(!root.checked)
    }
}
