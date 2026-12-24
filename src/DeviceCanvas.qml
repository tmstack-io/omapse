import QtQuick
import QtQuick.Controls
import QtQuick.Shapes

// 選んだ機器の図。ボタンを押して割り当ての編集対象を選ぶ。
// 右から左へ書く言語でも、机の上の実物と同じ向きのままにする。
Item {
    id: root
    LayoutMirroring.enabled: false
    LayoutMirroring.childrenInherit: false

    required property var controlsModel
    required property string deviceId
    required property string selectedControlId
    required property string activeControlId
    required property string sidePlate
    required property string stickMode

    signal controlSelected(string controlId)

    readonly property color line: Qt.tint(theme.background, theme.light ? "#30000000" : "#30ffffff")
    readonly property color bodyFill: Qt.tint(theme.background, theme.light ? "#0a000000" : "#10ffffff")
    readonly property color keyFill: Qt.tint(theme.background, theme.light ? "#16000000" : "#22ffffff")
    readonly property color keyHover: Qt.tint(theme.background, theme.light ? "#26000000" : "#34ffffff")

    // 上から見たマウスの輪郭。100×160の枠に描いた形を、置いた大きさに伸ばす。
    component MouseBody: Shape {
        id: body
        ShapePath {
            strokeColor: root.line
            strokeWidth: 1.5
            fillColor: root.bodyFill
            scale: Qt.size(body.width / 100, body.height / 160)
            PathSvg { path: "M 50 2 C 80 2 95 20 95 54 L 95 104 C 95 138 77 158 50 158 C 23 158 5 138 5 104 L 5 54 C 5 20 20 2 50 2 Z" }
        }
    }

    component Panel: Rectangle {
        radius: Math.max(8, theme.radius * 2)
        color: root.bodyFill
        border.color: root.line
        border.width: 1
    }

    // 機器ごとの縦横比を保ったまま、空いている領域いっぱいに広げる。
    readonly property real targetAspect: deviceId === "viper-v3-pro" ? 1.18 : 1.48
    readonly property real stageWidth: Math.max(240, Math.min(width, height * targetAspect))

    Item {
        id: stage
        anchors.centerIn: parent
        width: root.stageWidth
        height: root.stageWidth / root.targetAspect

        // Tartarus: キー群、親指側、パームレスト。
        Panel {
            visible: root.deviceId === "tartarus-v2-pro"
            x: stage.width * 0.02
            y: stage.height * 0.03
            width: stage.width * 0.62
            height: stage.height * 0.74
        }

        Panel {
            visible: root.deviceId === "tartarus-v2-pro"
            x: stage.width * 0.655
            y: stage.height * 0.03
            width: stage.width * 0.335
            height: stage.height * 0.74
        }

        Panel {
            visible: root.deviceId === "tartarus-v2-pro"
            x: stage.width * 0.08
            y: stage.height * 0.78
            width: stage.width * 0.44
            height: stage.height * 0.16
            Label {
                anchors.centerIn: parent
                text: qsTr("Palm Rest")
                color: theme.colors.muted
                font.pixelSize: 12
            }
        }

        // 4方向・8方向のときの、スティックの中心。
        Rectangle {
            visible: root.deviceId === "tartarus-v2-pro" && root.stickMode !== "analog"
            readonly property real size: Math.min(stage.width * 0.068, stage.height * 0.088)
            x: stage.width * 0.822 - size / 2
            y: stage.height * 0.4375 - size / 2
            width: size
            height: size
            radius: size / 2
            color: theme.background
            border.color: root.line
            border.width: 1
        }

        MouseBody {
            visible: root.deviceId === "viper-v3-pro"
            x: stage.width * 0.24
            y: stage.height * 0.04
            width: stage.width * 0.52
            height: stage.height * 0.90
        }

        // Naga: 左に上面、右にサイドプレート。
        MouseBody {
            visible: root.deviceId === "naga-v3-pro"
            x: stage.width * 0.03
            y: stage.height * 0.03
            width: stage.width * 0.42
            height: stage.height * 0.92
        }

        Panel {
            visible: root.deviceId === "naga-v3-pro"
            x: stage.width * 0.49
            y: stage.height * 0.08
            width: stage.width * 0.48
            height: stage.height * 0.82

            Label {
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.margins: 12
                text: qsTr("Side Plate")
                color: theme.colors.muted
                font.pixelSize: 11
            }
        }

        Repeater {
            model: root.controlsModel
            delegate: Rectangle {
                id: keyCap
                required property var modelData
                objectName: "ctrl_" + modelData.id

                readonly property bool isAnalog: modelData.group === "analog"
                readonly property bool isSelected: root.selectedControlId === modelData.id
                readonly property bool isPressed: root.activeControlId === modelData.id
                readonly property bool isRemapped: modelData.remapped === true
                readonly property bool isDisabled: modelData.kind === "disabled"
                // 塗りの上に載る文字の色。押している間は地と文字を反転させる。
                readonly property color ink: isPressed ? theme.background
                                           : isSelected ? theme.accentForeground
                                           : theme.foreground
                readonly property color faintInk: isPressed || isSelected ? ink : theme.colors.muted

                x: stage.width * modelData.x
                y: stage.height * modelData.y
                width: Math.max(36, stage.width * modelData.w)
                height: Math.max(30, stage.height * modelData.h)
                radius: isAnalog ? Math.min(width, height) / 2 : Math.max(3, Math.min(6, theme.radius))

                color: isPressed ? theme.foreground
                     : isSelected ? theme.accent
                     : isDisabled ? "transparent"
                     : capMouse.containsMouse ? root.keyHover
                     : root.keyFill

                border.width: isRemapped && !isDisabled && !isSelected && !isPressed ? 2 : 1
                border.color: isPressed ? theme.foreground
                            : isSelected ? theme.accent
                            : isRemapped && !isDisabled ? theme.accent
                            : root.line

                Label {
                    visible: !keyCap.isAnalog
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.leftMargin: 5
                    anchors.topMargin: 3
                    width: parent.width - 10
                    text: keyCap.modelData.label
                    font.pixelSize: 9
                    color: keyCap.faintInk
                    elide: Text.ElideRight
                }

                Label {
                    anchors.centerIn: parent
                    anchors.verticalCenterOffset: keyCap.isAnalog ? 0 : 5
                    width: parent.width - 8
                    // 無効にした入力は、標準の動作に取り消し線を引いて示す。
                    text: keyCap.isDisabled ? keyCap.modelData.defaultLabel : keyCap.modelData.bindingText
                    font.pixelSize: keyCap.width < 58 ? 10 : 12
                    // 長い割り当ては、切る前にまず文字を小さくして収める。
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: 8
                    font.bold: !keyCap.isDisabled
                    font.strikeout: keyCap.isDisabled
                    color: keyCap.isDisabled && !keyCap.isSelected && !keyCap.isPressed ? theme.colors.muted : keyCap.ink
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                }

                MouseArea {
                    id: capMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.controlSelected(keyCap.modelData.id)
                }
            }
        }
    }
}
