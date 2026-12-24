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

    function startNewProfile() { newProfileBox.startEditing() }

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

        SectionLabel { text: qsTr("Profiles") }

        ListView {
            id: profileList
            objectName: "profileList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 34
            // 一覧は中身の高さまでにして、余った高さは機器の設定の上に空ける。
            Layout.maximumHeight: contentHeight
            clip: true
            spacing: 2
            model: backend.profiles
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

        InputBox {
            id: newProfileBox
            objectName: "newProfileBox"
            Layout.fillWidth: true
            placeholder: qsTr("New profile name")
            onAccepted: {
                if (text.trim() !== "")
                    backend.addProfile(text)
                text = ""
                stopEditing()
            }
            onCanceled: {
                text = ""
                stopEditing()
            }
        }

        Divider {}

        SectionLabel { text: qsTr("Profile settings") }

        InputBox {
            id: nameBox
            objectName: "profileNameBox"
            Layout.fillWidth: true
            placeholder: qsTr("Name")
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
            visible: backend.editProfileIsDefault
            text: qsTr("Used when no other profile matches the focused app.")
            wrapMode: Text.Wrap
            font.pixelSize: 12
            color: theme.colors.muted
        }

        Flow {
            Layout.fillWidth: true
            visible: !backend.editProfileIsDefault && (backend.editProfileRules.length > 0 || suggestion.visible)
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

            // 直前に使っていたアプリを、1回押すだけで足せるようにする。
            Rectangle {
                id: suggestion
                objectName: "ruleSuggestion"
                visible: backend.lastAppClass !== "" && backend.editProfileRules.indexOf(backend.lastAppClass) < 0
                width: Math.min(suggestionLabel.implicitWidth + 16, parent.width)
                height: 24
                radius: Math.min(theme.radius, 12)
                color: suggestionMouse.containsMouse ? pane.hover : "transparent"
                border.width: 1
                border.color: theme.accent

                Label {
                    id: suggestionLabel
                    anchors.centerIn: parent
                    text: qsTr("+ %1").arg(backend.lastAppClass)
                    font.pixelSize: 12
                }

                MouseArea {
                    id: suggestionMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: backend.addProfileRule(backend.editProfileId, backend.lastAppClass)
                }
            }
        }

        InputBox {
            id: ruleBox
            objectName: "ruleBox"
            Layout.fillWidth: true
            visible: !backend.editProfileIsDefault
            placeholder: qsTr("Window class, e.g. steam_app_*")
            onAccepted: {
                backend.addProfileRule(backend.editProfileId, text)
                text = ""
            }
            onCanceled: {
                text = ""
                stopEditing()
            }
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

        Item { Layout.fillHeight: true }

        Divider {}

        SectionLabel { text: qsTr("Device") }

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
