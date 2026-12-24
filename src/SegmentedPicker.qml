import QtQuick
import QtQuick.Controls

// いくつかの選択肢から1つを選ぶ切り替え。
Rectangle {
    id: root

    // [{ value: "4way", label: "4方向" }, …]
    property var options: []
    property string current: ""
    // 印を付ける選択肢。選択とは別に、機器の今の状態を示すのに使う。
    property string marked: ""
    // 各選択肢のobjectNameの前に付ける。テストが選択肢を探すのに使う。
    property string namePrefix: ""
    // trueなら幅いっぱいを等分し、falseなら文字の幅に合わせる。
    property bool stretch: false
    signal picked(string value)

    readonly property color line: Qt.tint(theme.background, theme.light ? "#30000000" : "#30ffffff")
    readonly property color hover: Qt.tint(theme.background, theme.light ? "#14000000" : "#1cffffff")

    implicitHeight: 32
    implicitWidth: segments.implicitWidth + 2
    radius: Math.min(theme.radius, height / 2)
    color: "transparent"
    border.width: 1
    border.color: line

    Row {
        id: segments
        anchors.fill: parent
        anchors.margins: 1

        Repeater {
            model: root.options
            delegate: Rectangle {
                id: segment
                required property var modelData
                objectName: root.namePrefix + modelData.value
                readonly property bool isCurrent: root.current === modelData.value

                width: root.stretch ? segments.width / root.options.length : caption.implicitWidth + 26
                height: segments.height
                radius: Math.max(0, root.radius - 1)
                color: isCurrent ? theme.accent : mouse.containsMouse ? root.hover : "transparent"

                Label {
                    id: caption
                    anchors.centerIn: parent
                    text: segment.modelData.label
                    font.pixelSize: 12
                    font.bold: segment.isCurrent
                    color: segment.isCurrent ? theme.accentForeground : theme.foreground
                }

                Rectangle {
                    objectName: "mark"
                    visible: root.marked !== "" && root.marked === segment.modelData.value
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 3
                    width: caption.implicitWidth
                    height: 2
                    color: caption.color
                }

                MouseArea {
                    id: mouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.picked(segment.modelData.value)
                }
            }
        }
    }
}
