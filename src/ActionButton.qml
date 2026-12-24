import QtQuick
import QtQuick.Controls

// 押すと1つの操作をするボタン。Materialのボタンは塗りと影をシェーダーで描き、
// ソフトウェア描画では消えるので、矩形だけで描く。
Rectangle {
    id: root

    property string text: ""
    // 主要な操作や、オンになっている切り替えを塗りで示す。
    property bool primary: false
    signal clicked()

    readonly property color line: Qt.tint(theme.background, theme.light ? "#30000000" : "#30ffffff")
    readonly property color hover: Qt.tint(theme.background, theme.light ? "#14000000" : "#1cffffff")

    implicitHeight: 32
    implicitWidth: caption.implicitWidth + 28
    radius: Math.min(theme.radius, height / 2)
    color: primary ? theme.accent : mouse.containsMouse ? hover : "transparent"
    border.width: primary ? 0 : 1
    border.color: line
    opacity: enabled ? 1 : 0.4

    Label {
        id: caption
        anchors.centerIn: parent
        width: Math.min(implicitWidth, root.width - 12)
        text: root.text
        font.pixelSize: 12
        font.bold: root.primary
        color: root.primary ? theme.accentForeground : theme.foreground
        horizontalAlignment: Text.AlignHCenter
        elide: Text.ElideRight
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: root.clicked()
    }
}
