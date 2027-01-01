import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// 選んだ入力に動作を割り当てる右の列。選んだ動作に必要な欄だけを出す。
Rectangle {
    id: editor

    required property var control
    required property var keyOptions
    required property string analogStick
    // Hypershiftレイヤーの割り当てを編集しているか。
    required property bool hypershiftLayer
    // キーの入力待ちかどうか。
    property bool capturing: false
    // 「割り当て」を選んだが、まだキーを決めていない状態。キーが決まるまで設定は変えない。
    property bool choosingKey: false

    signal setDefaultRequested()
    signal setDisabledRequested()
    signal setComboRequested(var modifiers, string keyToken)
    signal qtKeyCaptured(int qtKey, int qtModifiers)
    signal analogStickSelected(string stick)

    readonly property color line: Qt.tint(theme.background, theme.light ? "#30000000" : "#30ffffff")
    color: Qt.tint(theme.background, theme.light ? "#07000000" : "#0cffffff")

    readonly property string controlId: control && control.id ? control.id : ""
    readonly property bool isAnalogControl: control && control.group === "analog"
    // Hypershiftレイヤーでは変えられない入力（Hypershiftのボタン自身）。
    readonly property bool locked: !!(control && control.locked)
    readonly property string currentKind: control && control.kind ? control.kind : "default"
    readonly property var currentModifiers: control && control.modifiers ? control.modifiers : []
    readonly property string currentKeyToken: control && control.key ? control.key : ""
    // キーを出さない動作（DPIの切り替えとHypershift）。修飾キーと組み合わせない。
    readonly property bool specialAction: currentKeyToken.startsWith("DPI_") || currentKeyToken === "HYPERSHIFT"
    // 画面に出す動作。キーを選んでいる途中は、設定より先に「割り当て」を示す。
    readonly property string shownKind: choosingKey ? "key" : currentKind

    // 別の入力を選んだら、途中だった入力待ちはやめる。
    onControlIdChanged: {
        capturing = false
        choosingKey = false
    }
    onHypershiftLayerChanged: {
        capturing = false
        choosingKey = false
    }
    onCurrentKindChanged: {
        if (currentKind === "key")
            choosingKey = false
    }
    onCapturingChanged: {
        if (capturing)
            captureBox.forceActiveFocus()
    }

    function toggleModifier(mod) {
        const mods = []
        for (let i = 0; i < currentModifiers.length; ++i)
            mods.push(currentModifiers[i])
        const idx = mods.indexOf(mod)
        if (idx >= 0)
            mods.splice(idx, 1)
        else
            mods.push(mod)
        capturing = false
        // キーがなく修飾キーも全部外したら、割り当てるものがない。キーを選ぶ状態のまま、既定の動作へ戻す。
        if (mods.length === 0 && currentKeyToken === "") {
            choosingKey = true
            editor.setDefaultRequested()
        } else {
            editor.setComboRequested(mods, currentKeyToken)
        }
    }

    // 一覧の中の、今の割り当ての行。Shift付きの割り当ては、Shiftを押しながら出る文字の行があればその行。
    function keyIndexForToken(tok) {
        const shift = currentModifiers.indexOf("Shift") >= 0 || currentModifiers.indexOf("RShift") >= 0
        let plain = -1
        for (let i = 0; i < keyOptions.length; ++i) {
            if (keyOptions[i].token !== tok)
                continue
            if (keyOptions[i].shift === shift)
                return i
            if (!keyOptions[i].shift)
                plain = i
        }
        return plain
    }

    // 入力待ちを始める、またはやめる。割り当てがまだなければ、キーを選ぶ状態から始める。
    function toggleCapture() {
        if (isAnalogControl || locked || controlId === "")
            return
        if (capturing) {
            capturing = false
            choosingKey = false
        } else {
            choosingKey = currentKind !== "key"
            capturing = true
        }
    }

    function pickKind(kind) {
        if (kind === "default") {
            capturing = false
            choosingKey = false
            editor.setDefaultRequested()
        } else if (kind === "disabled") {
            capturing = false
            choosingKey = false
            editor.setDisabledRequested()
        } else if (currentKind !== "key") {
            toggleCapture()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 18
        spacing: 14

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 3

            Label {
                objectName: "selectedControlTitle"
                Layout.fillWidth: true
                text: editor.isAnalogControl
                      ? qsTr("Analog Thumbstick")
                      : (editor.control && editor.control.label ? editor.control.label : qsTr("None"))
                font.pixelSize: 20
                font.bold: true
                elide: Text.ElideRight
            }

            Label {
                Layout.fillWidth: true
                text: editor.isAnalogControl
                      ? qsTr("Gamepad analog axes")
                      : (editor.control && editor.control.defaultLabel
                         ? qsTr("Default action: %1").arg(editor.control.defaultLabel)
                         : "")
                font.pixelSize: 12
                color: theme.colors.muted
                elide: Text.ElideRight
            }

            // 標準レイヤーの表示に添える、Hypershiftを押している間の動作。標準と同じなら出さない。
            Label {
                objectName: "hypershiftAction"
                Layout.fillWidth: true
                visible: !!(editor.control && editor.control.hypershiftText)
                text: visible ? qsTr("With Hypershift: %1").arg(editor.control.hypershiftText) : ""
                font.pixelSize: 12
                color: theme.colors.muted
                elide: Text.ElideRight
            }
        }

        // アナログスティックの出力先。
        ColumnLayout {
            Layout.fillWidth: true
            visible: editor.isAnalogControl
            spacing: 10

            SegmentedPicker {
                Layout.fillWidth: true
                stretch: true
                namePrefix: "analog_"
                current: editor.analogStick
                options: [
                    { value: "left", label: qsTr("Left Stick") },
                    { value: "right", label: qsTr("Right Stick") }
                ]
                onPicked: function(value) { editor.analogStickSelected(value) }
            }

            Label {
                Layout.fillWidth: true
                text: qsTr("The thumbstick reaches games as this stick of the device's own gamepad. The mode is saved with the profile, so each app can use its own.")
                wrapMode: Text.Wrap
                font.pixelSize: 12
                color: theme.colors.muted
            }
        }

        // ボタンや方向キーの動作。
        Label {
            objectName: "lockedNote"
            Layout.fillWidth: true
            visible: editor.locked
            text: qsTr("This button is Hypershift. Holding it switches the other inputs to this layer, so it can't be changed here.")
            wrapMode: Text.Wrap
            font.pixelSize: 12
            color: theme.colors.muted
        }

        ColumnLayout {
            Layout.fillWidth: true
            visible: !editor.isAnalogControl && !editor.locked
            spacing: 12

            SegmentedPicker {
                Layout.fillWidth: true
                stretch: true
                namePrefix: "mode_"
                current: editor.shownKind
                options: [
                    { value: "default", label: qsTr("Default") },
                    { value: "key", label: qsTr("Remap") },
                    { value: "disabled", label: qsTr("Disable") }
                ]
                onPicked: function(value) { editor.pickKind(value) }
            }

            Label {
                Layout.fillWidth: true
                visible: editor.shownKind !== "key"
                text: editor.shownKind === "disabled"
                      ? qsTr("This input does nothing.")
                      : editor.hypershiftLayer
                        ? qsTr("This input keeps its default action while Hypershift is held. Choose Remap to send a key or a shortcut instead.")
                        : qsTr("This input keeps its default action. Choose Remap to send a key or a shortcut instead.")
                wrapMode: Text.Wrap
                font.pixelSize: 12
                color: theme.colors.muted
            }

            // キーの入力待ちの枠。
            Rectangle {
                id: captureBox
                objectName: "captureBox"
                Layout.fillWidth: true
                Layout.preferredHeight: 72
                visible: editor.shownKind === "key"
                radius: Math.min(4, theme.radius)
                color: editor.capturing
                       ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.16)
                       : theme.background
                border.width: editor.capturing ? 2 : 1
                border.color: editor.capturing ? theme.accent : editor.line

                Keys.onPressed: function(event) {
                    if (!editor.capturing)
                        return
                    event.accepted = true
                    if (event.key === Qt.Key_Escape && event.modifiers === Qt.NoModifier) {
                        editor.capturing = false
                        editor.choosingKey = false
                        return
                    }
                    editor.qtKeyCaptured(event.key, event.modifiers)
                    // 修飾キーだけのうちは、続く本体のキーを待つ。
                    if (event.key !== Qt.Key_Control && event.key !== Qt.Key_Shift
                        && event.key !== Qt.Key_Alt && event.key !== Qt.Key_Meta
                        && event.key !== Qt.Key_Super_L && event.key !== Qt.Key_Super_R) {
                        editor.capturing = false
                    }
                }

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 2

                    Label {
                        Layout.fillWidth: true
                        text: editor.capturing ? qsTr("Press a key or a shortcut…") : qsTr("Click to record")
                        font.pixelSize: 11
                        color: editor.capturing ? theme.foreground : theme.colors.muted
                        horizontalAlignment: Text.AlignHCenter
                        elide: Text.ElideRight
                    }

                    Label {
                        objectName: "currentBindingValue"
                        Layout.fillWidth: true
                        text: editor.currentKind === "key" && editor.control.bindingText ? editor.control.bindingText : "—"
                        font.pixelSize: 17
                        font.bold: true
                        horizontalAlignment: Text.AlignHCenter
                        elide: Text.ElideRight
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: editor.toggleCapture()
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                // キーを選ぶ前でも選べる。修飾キーだけを選ぶと、その修飾キーを押すボタンになる。
                visible: editor.shownKind === "key" && !editor.specialAction
                spacing: 6

                // 左側と右側の修飾キーを、1行ずつ出す。右側の名前は"R"で始まる。
                Repeater {
                    model: [
                        { title: qsTr("Left modifiers"), modifiers: ["Ctrl", "Shift", "Alt", "Super"] },
                        { title: qsTr("Right modifiers"), modifiers: ["RCtrl", "RShift", "RAlt", "RSuper"] }
                    ]
                    delegate: ColumnLayout {
                        id: side
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 6

                        Label {
                            text: side.modelData.title
                            font.pixelSize: 11
                            color: theme.colors.muted
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Repeater {
                                model: side.modelData.modifiers
                                delegate: ActionButton {
                                    required property string modelData
                                    objectName: "mod_" + modelData
                                    Layout.fillWidth: true
                                    implicitWidth: 0
                                    text: modelData.startsWith("R") ? modelData.slice(1) : modelData
                                    primary: editor.currentModifiers.indexOf(modelData) >= 0
                                    onClicked: editor.toggleModifier(modelData)
                                }
                            }
                        }
                    }
                }
            }

            // 押して入力できないキー（マウスボタンやメディアキー）と、DPIの切り替えは、一覧から選ぶ。
            ColumnLayout {
                Layout.fillWidth: true
                visible: editor.shownKind === "key"
                spacing: 6

                Label {
                    text: qsTr("Key or button")
                    font.pixelSize: 11
                    color: theme.colors.muted
                }

                ComboBox {
                    id: keyCombo
                    objectName: "keyCombo"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 40
                    model: editor.keyOptions
                    textRole: "label"
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    currentIndex: editor.keyIndexForToken(editor.currentKeyToken)
                    onActivated: function(index) {
                        if (index < 0 || index >= editor.keyOptions.length)
                            return
                        editor.capturing = false
                        const option = editor.keyOptions[index]
                        const mods = []
                        const shifts = []
                        // Shiftありとなしの両方の行があるキーは、選んだ行がShiftの有無を決める。
                        for (let i = 0; editor.currentKind === "key" && i < editor.currentModifiers.length; ++i) {
                            const mod = editor.currentModifiers[i]
                            if (option.shiftPair && (mod === "Shift" || mod === "RShift"))
                                shifts.push(mod)
                            else
                                mods.push(mod)
                        }
                        // すでに選んでいたShiftの左右は、そのまま使う。
                        if (option.shift)
                            mods.push(...(shifts.length > 0 ? shifts : ["Shift"]))
                        editor.setComboRequested(mods, option.token)
                    }
                }
            }
        }

        Item { Layout.fillHeight: true }
    }
}
