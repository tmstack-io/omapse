import QtQuick
import QtQuick.Controls

// 1行の入力欄。Enterで確定し、Escapeで取り消す。
Rectangle {
    id: root

    property alias text: input.text
    property string placeholder: ""
    readonly property bool editing: input.activeFocus
    // Enterで確定したとき。
    signal accepted()
    // 確定でもフォーカスが外れたときでも、編集が終わったとき。
    signal finished()
    signal canceled()

    function startEditing() { input.forceActiveFocus() }
    function selectAll() { input.selectAll() }
    function stopEditing() { input.focus = false }

    readonly property color line: Qt.tint(theme.background, theme.light ? "#30000000" : "#30ffffff")

    implicitHeight: 32
    radius: Math.min(4, theme.radius)
    color: theme.background
    border.width: input.activeFocus ? 2 : 1
    border.color: input.activeFocus ? theme.accent : line

    TextInput {
        id: input
        objectName: "input"
        anchors.fill: parent
        anchors.leftMargin: 10
        anchors.rightMargin: 10
        verticalAlignment: TextInput.AlignVCenter
        font.pixelSize: 13
        color: theme.foreground
        selectionColor: theme.accent
        selectedTextColor: theme.accentForeground
        selectByMouse: true
        clip: true
        onAccepted: root.accepted()
        onEditingFinished: root.finished()
        Keys.onEscapePressed: root.canceled()
    }

    Label {
        anchors.fill: input
        visible: input.text === ""
        text: root.placeholder
        font.pixelSize: 13
        color: theme.colors.muted
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
}
