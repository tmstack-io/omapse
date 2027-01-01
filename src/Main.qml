import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1160
    height: 720
    minimumWidth: 1000
    minimumHeight: 640
    visible: true
    title: "Omapse"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    // 文字やキーを入力している間は、1文字のショートカットを止める。
    readonly property bool typing: (activeFocusItem instanceof TextInput) || bindingEditor.capturing || confirm.opened
                                   || appPicker.opened

    // タブに出す機器と、「ほかのデバイス」にまとめる機器。
    readonly property var listedDevices: backend.devices.filter(function(device) { return device.listed })
    readonly property var otherDevices: backend.devices.filter(function(device) { return !device.listed })

    readonly property color line: Qt.tint(theme.background, theme.light ? "#30000000" : "#30ffffff")
    readonly property color surface: Qt.tint(theme.background, theme.light ? "#07000000" : "#0cffffff")
    readonly property color hover: Qt.tint(theme.background, theme.light ? "#14000000" : "#1cffffff")

    onActiveChanged: backend.setWindowActive(active)
    Component.onCompleted: backend.setWindowActive(active)

    function connectionLabel(connection) {
        if (connection === "wired")
            return qsTr("Connected by cable")
        if (connection === "receiver")
            return qsTr("Receiver detected")
        if (connection === "dock")
            return qsTr("Connected through the dock")
        if (connection === "dock-away")
            return qsTr("On the dock, not responding")
        return qsTr("Not connected")
    }

    function remappingCount() {
        let count = 0
        for (let i = 0; i < backend.devices.length; ++i) {
            if (backend.devices[i].remapping)
                ++count
        }
        return count
    }

    function stickModeOptions() {
        const labels = { "4way": qsTr("4-Way"), "8way": qsTr("8-Way"), "analog": qsTr("Analog") }
        const out = []
        for (let i = 0; i < backend.availableStickModes.length; ++i) {
            const mode = backend.availableStickModes[i]
            out.push({ value: mode, label: labels[mode] })
        }
        return out
    }

    function sidePlateOptions() {
        const out = []
        for (let i = 0; i < backend.availableSidePlates.length; ++i) {
            const plate = backend.availableSidePlates[i]
            out.push({ value: plate, label: qsTr("%1 buttons").arg(plate) })
        }
        return out
    }

    Shortcut { sequence: "?"; enabled: !win.typing; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: Qt.quit() }
    // 押し続けている間に、開始と停止を繰り返さない。
    Shortcut { sequence: "Space"; autoRepeat: false; enabled: !win.typing; onActivated: backend.toggleRemapper() }
    Shortcut { sequence: "1"; enabled: !win.typing; onActivated: backend.selectDeviceByIndex(0) }
    Shortcut { sequence: "2"; enabled: !win.typing; onActivated: backend.selectDeviceByIndex(1) }
    Shortcut { sequence: "3"; enabled: !win.typing; onActivated: backend.selectDeviceByIndex(2) }
    Shortcut { sequence: "4"; enabled: !win.typing; onActivated: backend.selectDeviceByIndex(3) }
    Shortcut { sequence: "N"; enabled: !win.typing; onActivated: profilePane.startNewProfile() }
    Shortcut { sequence: "M"; enabled: !win.typing && backend.availableStickModes.length > 0; onActivated: backend.cycleStickMode() }
    Shortcut { sequence: "R"; enabled: !win.typing; onActivated: bindingEditor.toggleCapture() }
    Shortcut { sequence: "H"; enabled: !win.typing; onActivated: backend.setHypershiftLayer(!backend.hypershiftLayer) }

    Item {
        id: content
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // 上部バー: 機器のタブと、リマップの状態・開始／停止。
            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: 58
                Layout.maximumHeight: 58
                spacing: 0

                // 入りきらないときは、横にスクロールする。
                ListView {
                    id: deviceTabs
                    objectName: "deviceTabs"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredWidth: contentWidth
                    Layout.maximumWidth: contentWidth
                    orientation: ListView.Horizontal
                    boundsBehavior: Flickable.StopAtBounds
                    clip: true
                    // タブの幅はまちまちなので、見えていない分も作って全体の幅を測る。
                    cacheBuffer: 4000
                    keyNavigationEnabled: false
                    highlightMoveDuration: 0
                    model: win.listedDevices
                    // 選んだ機器のタブが見えるところまで動かす。
                    currentIndex: {
                        for (let i = 0; i < win.listedDevices.length; ++i) {
                            if (win.listedDevices[i].id === backend.selectedDeviceId)
                                return i
                        }
                        return -1
                    }
                    delegate: Rectangle {
                        id: tab
                        required property var modelData
                        objectName: "device_" + modelData.id
                        readonly property bool selected: backend.selectedDeviceId === modelData.id

                        width: tabContent.implicitWidth + 36
                        height: ListView.view.height
                        color: selected ? win.surface : tabMouse.containsMouse ? win.hover : "transparent"

                        RowLayout {
                            id: tabContent
                            anchors.centerIn: parent
                            spacing: 10

                            StateDot { connection: tab.modelData.state }

                            ColumnLayout {
                                spacing: 1

                                Label {
                                    text: tab.modelData.name
                                    font.pixelSize: 13
                                    font.bold: tab.selected
                                }

                                Label {
                                    text: win.connectionLabel(tab.modelData.state)
                                    font.pixelSize: 11
                                    color: theme.colors.muted
                                }
                            }
                        }

                        Rectangle {
                            visible: tab.selected
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            height: 2
                            color: theme.accent
                        }

                        MouseArea {
                            id: tabMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: backend.selectDevice(tab.modelData.id)
                        }
                    }
                }

                // つながっておらず、設定も変えていない機器。選ぶとタブに出る。
                ActionButton {
                    id: otherDevicesButton
                    objectName: "otherDevicesButton"
                    Layout.leftMargin: 10
                    visible: win.otherDevices.length > 0
                    text: qsTr("Other devices") + "  ▼"
                    onClicked: otherDevicesMenu.opened ? otherDevicesMenu.close() : otherDevicesMenu.open()

                    Popup {
                        id: otherDevicesMenu
                        objectName: "otherDevicesMenu"
                        x: win.rightToLeft ? parent.width - width : 0
                        y: parent.height + 4
                        margins: 8
                        padding: 6
                        focus: true
                        // ボタンを押して閉じたときに、同じ押下でもう一度開かないようにする。
                        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
                        background: Rectangle {
                            color: theme.background
                            border.color: win.line
                            radius: theme.radius
                        }

                        ListView {
                            implicitWidth: 260
                            implicitHeight: Math.min(contentHeight, 9 * 36 - 2)
                            clip: true
                            spacing: 2
                            boundsBehavior: Flickable.StopAtBounds
                            LayoutMirroring.enabled: win.rightToLeft
                            LayoutMirroring.childrenInherit: true
                            model: win.otherDevices
                            delegate: Rectangle {
                                id: otherDevice
                                required property var modelData
                                objectName: "otherDevice_" + modelData.id
                                width: ListView.view.width
                                height: 34
                                radius: Math.min(4, theme.radius)
                                color: otherMouse.containsMouse ? win.hover : "transparent"

                                Label {
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 10
                                    text: otherDevice.modelData.name
                                    font.pixelSize: 13
                                    verticalAlignment: Text.AlignVCenter
                                    elide: Text.ElideRight
                                }

                                MouseArea {
                                    id: otherMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        otherDevicesMenu.close()
                                        backend.selectDevice(otherDevice.modelData.id)
                                    }
                                }
                            }
                        }
                    }
                }

                Item { Layout.fillWidth: true }

                StateDot {
                    connection: backend.remapperRunning ? "wired" : "offline"
                }

                Label {
                    objectName: "engineStatus"
                    Layout.leftMargin: 8
                    Layout.rightMargin: 14
                    text: backend.remapperRunning
                          ? qsTr("Remapping %Ln devices", "", win.remappingCount())
                          : qsTr("Remapper stopped")
                    font.pixelSize: 12
                }

                ActionButton {
                    objectName: "engineButton"
                    Layout.rightMargin: 14
                    Layout.preferredWidth: Math.max(88, implicitWidth)
                    text: backend.remapperRunning ? qsTr("Stop") : qsTr("Start")
                    primary: !backend.remapperRunning
                    onClicked: backend.toggleRemapper()
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: win.line
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                ProfilePane {
                    id: profilePane
                    objectName: "profilePane"
                    Layout.preferredWidth: 250
                    Layout.fillHeight: true
                    onResetRequested: confirm.ask(qsTr("Reset every binding in “%1” to its default?").arg(backend.editProfileName),
                                                  qsTr("Reset"), function() { backend.resetProfileBindings() })
                    onDeleteRequested: confirm.ask(qsTr("Delete the profile “%1”?").arg(backend.editProfileName),
                                                   qsTr("Delete"), function() { backend.deleteProfile(backend.editProfileId) })
                    onAddAppRequested: appPicker.open()
                }

                Rectangle {
                    Layout.preferredWidth: 1
                    Layout.fillHeight: true
                    color: win.line
                }

                // 中央: 問題の知らせ、編集中のプロファイル、機器図。
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 0

                    Rectangle {
                        objectName: "problemBanner"
                        visible: backend.problems.length > 0
                        Layout.fillWidth: true
                        Layout.margins: 16
                        Layout.bottomMargin: 0
                        implicitHeight: problemColumn.implicitHeight + 20
                        radius: Math.min(4, theme.radius)
                        color: win.surface
                        border.width: 1
                        border.color: theme.colors.red

                        RowLayout {
                            anchors.fill: parent
                            anchors.margins: 10
                            spacing: 10

                            Label {
                                Layout.alignment: Qt.AlignTop
                                text: "!"
                                font.pixelSize: 13
                                font.bold: true
                                color: theme.colors.red
                            }

                            ColumnLayout {
                                id: problemColumn
                                Layout.fillWidth: true
                                spacing: 4

                                Repeater {
                                    model: backend.problems
                                    delegate: Label {
                                        required property string modelData
                                        Layout.fillWidth: true
                                        text: modelData
                                        wrapMode: Text.Wrap
                                        font.pixelSize: 12
                                    }
                                }
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.margins: 18
                        Layout.bottomMargin: 6
                        spacing: 12

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            Label {
                                objectName: "profileTitle"
                                Layout.fillWidth: true
                                text: backend.editProfileName
                                font.pixelSize: 20
                                font.bold: true
                                elide: Text.ElideRight
                            }

                            Label {
                                objectName: "profileSubtitle"
                                Layout.fillWidth: true
                                text: !backend.selectedDeviceEnabled ? qsTr("This device is not remapped")
                                    : backend.editProfileId === backend.inUseProfileId
                                      ? qsTr("In use · %Ln bindings changed", "", backend.remappedCount)
                                      : qsTr("Not in use now · %Ln bindings changed", "", backend.remappedCount)
                                font.pixelSize: 12
                                color: theme.colors.muted
                                elide: Text.ElideRight
                            }
                        }

                        SegmentedPicker {
                            visible: backend.availableStickModes.length > 0
                            namePrefix: "stickMode_"
                            current: backend.activeStickMode
                            options: win.stickModeOptions()
                            onPicked: function(value) { backend.setStickMode(value) }
                        }

                        // スティックの向き。機器に書くので、どのモードでも効く。
                        SegmentedPicker {
                            visible: backend.availableStickModes.length > 0
                            namePrefix: "stickDirection_"
                            current: backend.activeStickRotated ? "rotated" : "unrotated"
                            options: [
                                { value: "unrotated", label: qsTr("Unrotated") },
                                { value: "rotated", label: qsTr("Rotated") }
                            ]
                            onPicked: function(value) { backend.setStickRotated(value === "rotated") }
                        }

                        // 機器に付いているサイドパネル。図で選んでいるプレートとは別に、リマップはこのプレートの割り当てを使う。
                        Label {
                            objectName: "attachedPlate"
                            visible: backend.availableSidePlates.length > 0 && backend.attachedSidePlate !== ""
                            text: backend.attachedSidePlate === "none"
                                  ? qsTr("No side plate attached")
                                  : qsTr("Attached: %1").arg(qsTr("%1 buttons").arg(backend.attachedSidePlate))
                            font.pixelSize: 12
                            color: theme.colors.muted
                        }

                        SegmentedPicker {
                            visible: backend.availableSidePlates.length > 0
                            namePrefix: "plate_"
                            current: backend.selectedSidePlate
                            marked: backend.attachedSidePlate
                            options: win.sidePlateOptions()
                            onPicked: function(value) { backend.setSidePlate(value) }
                        }
                    }

                    // 図と編集欄で扱うレイヤーと、4方向の斜め入力の幅。
                    GridLayout {
                        columns: 2
                        Layout.fillWidth: true
                        Layout.leftMargin: 18
                        Layout.rightMargin: 18
                        columnSpacing: 12

                        SegmentedPicker {
                            namePrefix: "layer_"
                            current: backend.hypershiftLayer ? "hypershift" : "standard"
                            options: [
                                { value: "standard", label: qsTr("Standard") },
                                { value: "hypershift", label: "Hypershift" }
                            ]
                            onPicked: function(value) { backend.setHypershiftLayer(value === "hypershift") }
                        }

                        RowLayout {
                            id: diagonalOptions
                            visible: backend.activeStickMode === "4way"
                            Layout.fillWidth: true
                            spacing: 8

                            Label {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignRight
                                text: qsTr("Diagonal width")
                                font.pixelSize: 12
                                color: theme.colors.muted
                            }

                            SegmentedPicker {
                                namePrefix: "diagonalWidth_"
                                current: String(backend.diagonalWidth)
                                options: [
                                    { value: "15", label: "15°" },
                                    { value: "30", label: "30°" },
                                    { value: "45", label: "45°" }
                                ]
                                onPicked: function(value) { backend.setDiagonalWidth(Number(value)) }
                            }
                        }

                        Label {
                            objectName: "layerNote"
                            Layout.columnSpan: diagonalOptions.visible ? 2 : 1
                            Layout.fillWidth: true
                            visible: backend.hypershiftLayer
                            text: backend.hasHypershiftButton
                                  ? qsTr("These bindings apply while a Hypershift button is held.")
                                  : qsTr("No button is Hypershift. Assign Hypershift to a button in the Standard layer first.")
                            font.pixelSize: 12
                            color: backend.hasHypershiftButton ? theme.colors.muted : theme.foreground
                            wrapMode: Text.Wrap
                        }
                    }

                    DeviceCanvas {
                        id: deviceCanvas
                        objectName: "deviceCanvas"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.margins: 18
                        Layout.topMargin: 6
                        Layout.bottomMargin: 6
                        opacity: backend.selectedDeviceEnabled ? 1 : 0.45
                        controlsModel: backend.controls
                        deviceId: backend.selectedDeviceId
                        selectedControlId: backend.selectedControlId
                        activeControlId: backend.activeControlId
                        sidePlate: backend.selectedSidePlate
                        stickMode: backend.activeStickMode
                        onControlSelected: function(cid) { backend.selectControl(cid) }
                    }

                    // 図の見方。
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.margins: 18
                        Layout.topMargin: 6
                        spacing: 18

                        Repeater {
                            model: [
                                { kind: "selected", label: qsTr("Selected") },
                                { kind: "changed", label: qsTr("Changed") },
                                { kind: "disabled", label: qsTr("Disabled") }
                            ]
                            delegate: RowLayout {
                                id: legendItem
                                required property var modelData
                                spacing: 6

                                Rectangle {
                                    implicitWidth: 16
                                    implicitHeight: 12
                                    radius: Math.min(3, theme.radius)
                                    color: legendItem.modelData.kind === "selected" ? theme.accent
                                         : legendItem.modelData.kind === "changed" ? win.hover : "transparent"
                                    border.width: legendItem.modelData.kind === "changed" ? 2 : 1
                                    border.color: legendItem.modelData.kind === "disabled" ? win.line : theme.accent
                                }

                                Label {
                                    text: legendItem.modelData.label
                                    font.pixelSize: 11
                                    font.strikeout: legendItem.modelData.kind === "disabled"
                                    color: theme.colors.muted
                                }
                            }
                        }

                        Item { Layout.fillWidth: true }

                        Label {
                            text: qsTr("Press ? for shortcuts")
                            font.pixelSize: 11
                            color: theme.colors.muted
                        }
                    }
                }

                Rectangle {
                    Layout.preferredWidth: 1
                    Layout.fillHeight: true
                    color: win.line
                }

                BindingEditor {
                    id: bindingEditor
                    objectName: "bindingEditor"
                    Layout.preferredWidth: 290
                    Layout.fillHeight: true
                    control: backend.selectedControl
                    keyOptions: backend.keyOptions
                    analogStick: backend.activeAnalogStick
                    hypershiftLayer: backend.hypershiftLayer
                    onSetDefaultRequested: backend.setBindingDefault()
                    onSetDisabledRequested: backend.setBindingDisabled()
                    onSetComboRequested: function(mods, tok) { backend.setBindingKeyCombo(mods, tok) }
                    onQtKeyCaptured: function(k, m) { backend.captureQtKey(k, m) }
                    onAnalogStickSelected: function(stick) { backend.setAnalogStick(stick) }
                }
            }
        }

        // 入力欄の外を押したら、入力を終える。押した操作そのものは下の部品に通す。
        MouseArea {
            anchors.fill: parent
            onPressed: function(mouse) {
                const item = win.activeFocusItem
                if (item instanceof TextInput) {
                    const point = item.mapFromItem(content, mouse.x, mouse.y)
                    if (!item.contains(point))
                        item.focus = false
                }
                mouse.accepted = false
            }
        }
    }

    // 取り消せない操作の確認。Escapeや枠の外を押して閉じたら、何もしない。
    Popup {
        id: confirm
        objectName: "confirm"
        anchors.centerIn: Overlay.overlay
        modal: true
        Overlay.modal: Rectangle { color: "#99000000" }
        focus: true
        padding: 22
        property string message: ""
        property string confirmLabel: ""
        property var action: null

        function ask(text, label, callback) {
            message = text
            confirmLabel = label
            action = callback
            open()
        }

        background: Rectangle {
            color: theme.background
            border.color: win.line
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 18
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                Layout.preferredWidth: 340
                text: confirm.message
                wrapMode: Text.Wrap
                font.pixelSize: 13
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Item { Layout.fillWidth: true }

                ActionButton {
                    objectName: "confirmCancel"
                    text: qsTr("Cancel")
                    onClicked: confirm.close()
                }

                ActionButton {
                    objectName: "confirmAccept"
                    text: confirm.confirmLabel
                    primary: true
                    onClicked: {
                        const action = confirm.action
                        confirm.close()
                        if (action)
                            action()
                    }
                }
            }
        }
    }

    AppPicker {
        id: appPicker
        objectName: "appPicker"
        taken: backend.editProfileRules
        rightToLeft: win.rightToLeft
        onPicked: function(appClass) { backend.addProfileRule(backend.editProfileId, appClass) }
    }

    // ショートカットの一覧。
    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        Overlay.modal: Rectangle { color: "#99000000" }
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: win.line
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Repeater {
                model: [
                    { keys: "1 – 4", action: qsTr("Switch device") },
                    { keys: "H", action: qsTr("Switch between the Standard and Hypershift layers") },
                    { keys: "M", action: qsTr("Cycle thumbstick mode") },
                    { keys: "N", action: qsTr("Create a new profile") },
                    { keys: "R", action: qsTr("Record a key or a shortcut") },
                    { keys: "Space", action: qsTr("Start or stop the remapper") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24

                    Label {
                        Layout.preferredWidth: 84
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
        }
    }
}
