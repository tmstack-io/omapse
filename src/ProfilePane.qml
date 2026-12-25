import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// 左の列。選んだ機器のプロファイル一覧、編集中のプロファイルの設定、機器ごとの設定を並べる。
Rectangle {
    id: pane

    // 取り消せない操作なので、確認は呼び出し側で出す。
    signal resetRequested()
    signal deleteRequested()

    // 結び付けるアプリを選ぶ画面は、ウィンドウ全体に重ねるので呼び出し側で出す。
    signal addAppRequested()

    // 空いている番号の名前でプロファイルを作り、そのまま名前を打ち直せるようにする。
    function startNewProfile() {
        nameBox.stopEditing()
        const names = backend.profiles.map(function(profile) { return profile.name })
        let number = names.length + 1
        while (names.indexOf(qsTr("Profile %1").arg(number)) >= 0)
            ++number
        backend.addProfile(qsTr("Profile %1").arg(number))
        nameBox.startEditing()
        nameBox.selectAll()
    }

    readonly property color line: Qt.tint(theme.background, theme.light ? "#30000000" : "#30ffffff")
    readonly property color hover: Qt.tint(theme.background, theme.light ? "#14000000" : "#1cffffff")
    color: Qt.tint(theme.background, theme.light ? "#07000000" : "#0cffffff")

    // 入力中でなければ、名前の欄を編集中のプロファイルに合わせる。
    function syncName() {
        if (!nameBox.editing)
            nameBox.text = backend.editProfileName
    }
    Component.onCompleted: syncName()
    Connections {
        target: backend
        function onStateChanged() { pane.syncName() }
    }

    // 列を区切る見出し。
    component Heading: Label {
        Layout.fillWidth: true
        font.pixelSize: 12
        font.bold: true
        elide: Text.ElideRight
    }

    // 見出しの下に並ぶ、設定ごとの名前。
    component SectionLabel: Label {
        Layout.fillWidth: true
        font.pixelSize: 11
        color: theme.colors.muted
        elide: Text.ElideRight
    }

    component Divider: Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 1
        color: pane.line
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 14
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Heading { text: qsTr("Profiles") }

            ActionButton {
                objectName: "newProfileButton"
                implicitHeight: 24
                text: qsTr("+ New")
                onClicked: pane.startNewProfile()
            }
        }

        ListView {
            id: profileList
            objectName: "profileList"
            Layout.fillWidth: true
            // 5件までは全部を見せ、それより多ければ一覧の中でスクロールする。
            Layout.preferredHeight: Math.min(contentHeight, 5 * 36 - 2)
            clip: true
            spacing: 2
            boundsBehavior: Flickable.StopAtBounds
            keyNavigationEnabled: false
            highlightMoveDuration: 0
            model: backend.profiles
            // 編集中のプロファイルが見えるところまで動かす。
            currentIndex: {
                for (let i = 0; i < backend.profiles.length; ++i) {
                    if (backend.profiles[i].editing)
                        return i
                }
                return -1
            }
            delegate: Rectangle {
                id: row
                required property var modelData
                objectName: "profile_" + modelData.id
                width: ListView.view.width
                height: 34
                radius: Math.min(4, theme.radius)
                color: modelData.editing ? theme.colors.selection : rowMouse.containsMouse ? pane.hover : "transparent"

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 8
                    spacing: 8

                    Label {
                        Layout.fillWidth: true
                        text: row.modelData.name
                        font.pixelSize: 13
                        font.bold: row.modelData.editing
                        elide: Text.ElideRight
                    }

                    Rectangle {
                        visible: row.modelData.inUse
                        implicitWidth: inUseLabel.implicitWidth + 12
                        implicitHeight: 18
                        radius: Math.min(theme.radius, 9)
                        color: "transparent"
                        border.width: 1
                        border.color: theme.colors.green

                        Label {
                            id: inUseLabel
                            anchors.centerIn: parent
                            text: qsTr("In use")
                            font.pixelSize: 10
                            color: theme.colors.green
                        }
                    }
                }

                MouseArea {
                    id: rowMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: backend.selectProfile(row.modelData.id)
                }
            }
        }

        Divider {}

        Heading {
            objectName: "settingsHeading"
            text: qsTr("Settings for “%1”").arg(backend.editProfileName)
        }

        // プロファイルごとの設定。高さが足りなければ、この中でスクロールする。下のボタンは常に見せる。
        Flickable {
            id: settings
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentHeight: settingsColumn.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            interactive: contentHeight > height
            // 続きがあることが分かるよう、あふれている間はバーを出したままにする。
            ScrollBar.vertical: ScrollBar { policy: settings.interactive ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff }

            ColumnLayout {
                id: settingsColumn
                width: settings.width - (settings.interactive ? 12 : 0)
                spacing: 10

                SectionLabel { text: qsTr("Name") }

                InputBox {
                    id: nameBox
                    objectName: "profileNameBox"
                    Layout.fillWidth: true
                    onAccepted: stopEditing()
                    onFinished: {
                        if (text.trim() !== "" && text.trim() !== backend.editProfileName)
                            backend.renameProfile(backend.editProfileId, text)
                        pane.syncName()
                    }
                    onCanceled: {
                        text = backend.editProfileName
                        stopEditing()
                    }
                }

                SectionLabel { text: qsTr("Apps that switch to this profile") }

                Label {
                    Layout.fillWidth: true
                    text: backend.editProfileIsDefault ? qsTr("Used when no other profile matches the focused app.")
                                                       : qsTr("This profile is used while one of its apps is focused.")
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                    color: theme.colors.muted
                }

                // 結び付けたアプリ。押すと外す。
                Flow {
                    Layout.fillWidth: true
                    visible: !backend.editProfileIsDefault && backend.editProfileRules.length > 0
                    spacing: 6

                    Repeater {
                        model: backend.editProfileRules
                        delegate: Rectangle {
                            id: chip
                            required property string modelData
                            objectName: "rule_" + modelData
                            width: Math.min(chipRow.implicitWidth + 16, parent.width)
                            height: 24
                            radius: Math.min(theme.radius, 12)
                            color: chipMouse.containsMouse ? pane.hover : "transparent"
                            border.width: 1
                            border.color: pane.line

                            Row {
                                id: chipRow
                                anchors.centerIn: parent
                                spacing: 6
                                Label { text: chip.modelData; font.pixelSize: 12 }
                                Label { text: "×"; font.pixelSize: 12; color: theme.colors.muted }
                            }

                            MouseArea {
                                id: chipMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: backend.removeProfileRule(backend.editProfileId, chip.modelData)
                            }
                        }
                    }
                }

                ActionButton {
                    objectName: "addAppButton"
                    Layout.fillWidth: true
                    visible: !backend.editProfileIsDefault
                    text: qsTr("+ Add an app")
                    onClicked: pane.addAppRequested()
                }

                SectionLabel {
                    visible: backend.dpiMax > 0
                    text: qsTr("DPI stages")
                }

                Label {
                    Layout.fillWidth: true
                    visible: backend.dpiMax > 0 && backend.dpiStages.length === 0
                    text: qsTr("Taken from the mouse the first time this profile is used.")
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                    color: theme.colors.muted
                }

                // 押したステージが有効になる。×で消す。
                Flow {
                    Layout.fillWidth: true
                    visible: backend.dpiMax > 0 && backend.dpiStages.length > 0
                    spacing: 6

                    Repeater {
                        model: backend.dpiStages
                        delegate: Rectangle {
                            id: stageChip
                            required property int modelData
                            required property int index
                            readonly property bool current: index === backend.dpiStage
                            objectName: "dpi_" + modelData
                            width: stageRow.implicitWidth + 16
                            height: 24
                            radius: Math.min(theme.radius, 12)
                            color: current ? theme.accent : stageMouse.containsMouse ? pane.hover : "transparent"
                            border.width: 1
                            border.color: current ? theme.accent : pane.line

                            MouseArea {
                                id: stageMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: backend.selectDpiStage(stageChip.index)
                            }

                            Row {
                                id: stageRow
                                anchors.centerIn: parent
                                spacing: 6

                                Label {
                                    text: stageChip.modelData
                                    font.pixelSize: 12
                                    font.bold: stageChip.current
                                    color: stageChip.current ? theme.accentForeground : theme.foreground
                                }

                                Label {
                                    objectName: "remove"
                                    visible: backend.dpiStages.length > 1
                                    text: "×"
                                    font.pixelSize: 12
                                    color: stageChip.current ? theme.accentForeground : theme.colors.muted

                                    MouseArea {
                                        anchors.fill: parent
                                        anchors.margins: -5
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: backend.removeDpiStage(stageChip.index)
                                    }
                                }
                            }
                        }
                    }
                }

                InputBox {
                    id: dpiBox
                    objectName: "dpiBox"
                    Layout.fillWidth: true
                    visible: backend.dpiMax > 0 && backend.dpiStages.length < 5
                    placeholder: qsTr("Add a DPI (%1–%2)").arg(100).arg(backend.dpiMax)
                    // 足せなかった値は、欄に残して見えるようにする。
                    onAccepted: {
                        if (backend.addDpiStage(parseInt(text)))
                            text = ""
                    }
                    onCanceled: {
                        text = ""
                        stopEditing()
                    }
                }
            }
        }

        ActionButton {
            objectName: "useProfileButton"
            Layout.fillWidth: true
            visible: !backend.autoSwitch && backend.editProfileId !== backend.inUseProfileId
            text: qsTr("Use this profile")
            primary: true
            onClicked: backend.useProfile(backend.editProfileId)
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            ActionButton {
                objectName: "resetProfileButton"
                Layout.fillWidth: true
                implicitWidth: 0
                text: qsTr("Reset bindings")
                enabled: backend.remappedCount > 0
                onClicked: pane.resetRequested()
            }

            ActionButton {
                objectName: "deleteProfileButton"
                Layout.fillWidth: true
                implicitWidth: 0
                visible: !backend.editProfileIsDefault
                text: qsTr("Delete")
                onClicked: pane.deleteRequested()
            }
        }

        Divider {}

        Heading { text: qsTr("Device") }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Label {
                Layout.fillWidth: true
                text: qsTr("Remap this device")
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }

            ToggleSwitch {
                objectName: "deviceEnabledSwitch"
                checked: backend.selectedDeviceEnabled
                onToggled: function(on) { backend.setDeviceEnabled(on) }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 1

                Label {
                    Layout.fillWidth: true
                    text: qsTr("Switch profiles with the focused app")
                    font.pixelSize: 12
                    wrapMode: Text.Wrap
                }

                Label {
                    objectName: "activeWindowLabel"
                    Layout.fillWidth: true
                    text: !backend.hyprlandConnected ? qsTr("Not connected to Hyprland")
                        : backend.activeWindowClass !== "" ? qsTr("Focused: %1").arg(backend.activeWindowClass)
                        : qsTr("No window focused")
                    font.pixelSize: 11
                    color: theme.colors.muted
                    elide: Text.ElideRight
                }
            }

            ToggleSwitch {
                objectName: "autoSwitchToggle"
                checked: backend.autoSwitch
                onToggled: function(on) { backend.setAutoSwitch(on) }
            }
        }
    }
}
