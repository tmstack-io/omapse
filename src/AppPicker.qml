import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// プロファイルに結び付けるアプリを選ぶ。開いているアプリの一覧から選ぶか、ウィンドウのクラス名を入力する。
Popup {
    id: picker

    // 選んだアプリの、ウィンドウのクラス名。
    signal picked(string appClass)
    // すでに結び付けてあるクラス名。一覧には出さない。
    property var taken: []
    property bool rightToLeft: false
    readonly property var apps: backend.openApps.filter(function(app) { return picker.taken.indexOf(app.appClass) < 0 })

    readonly property color line: Qt.tint(theme.background, theme.light ? "#30000000" : "#30ffffff")
    readonly property color hover: Qt.tint(theme.background, theme.light ? "#14000000" : "#1cffffff")

    function accept(appClass) {
        if (appClass.trim() === "")
            return
        close()
        picked(appClass.trim())
    }

    anchors.centerIn: Overlay.overlay
    modal: true
    Overlay.modal: Rectangle { color: "#99000000" }
    focus: true
    padding: 22
    // 開くたびに、いま開いているアプリを問い合わせる。
    onAboutToShow: {
        classBox.text = ""
        backend.refreshOpenApps()
    }

    background: Rectangle {
        color: theme.background
        border.color: picker.line
        radius: theme.radius
    }

    ColumnLayout {
        spacing: 12
        LayoutMirroring.enabled: picker.rightToLeft
        LayoutMirroring.childrenInherit: true

        Label {
            text: qsTr("Add an app")
            font.pixelSize: 15
            font.bold: true
        }

        Label {
            Layout.preferredWidth: 380
            text: qsTr("Pick an app that is open now. This profile is used while it is focused.")
            wrapMode: Text.Wrap
            font.pixelSize: 12
            color: theme.colors.muted
        }

        ListView {
            id: appList
            objectName: "openAppList"
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, 5 * 46 - 2)
            visible: count > 0
            clip: true
            spacing: 2
            boundsBehavior: Flickable.StopAtBounds
            // 続きがあることが分かるよう、あふれている間はバーを出したままにする。
            ScrollBar.vertical: ScrollBar {
                policy: appList.contentHeight > appList.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
            }
            model: picker.apps
            delegate: Rectangle {
                id: appRow
                required property var modelData
                objectName: "app_" + modelData.appClass
                width: appList.width - (appList.contentHeight > appList.height ? 12 : 0)
                height: 44
                radius: Math.min(4, theme.radius)
                color: appMouse.containsMouse ? picker.hover : "transparent"
                border.width: 1
                border.color: picker.line

                ColumnLayout {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    spacing: 1

                    Label {
                        Layout.fillWidth: true
                        text: appRow.modelData.appClass
                        font.pixelSize: 13
                        elide: Text.ElideRight
                    }

                    Label {
                        Layout.fillWidth: true
                        visible: text !== ""
                        text: appRow.modelData.title
                        font.pixelSize: 11
                        color: theme.colors.muted
                        elide: Text.ElideRight
                    }
                }

                MouseArea {
                    id: appMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: picker.accept(appRow.modelData.appClass)
                }
            }
        }

        Label {
            objectName: "noOpenApps"
            Layout.fillWidth: true
            visible: picker.apps.length === 0
            text: qsTr("No other apps are open.")
            font.pixelSize: 12
            color: theme.colors.muted
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: picker.line
        }

        Label {
            Layout.fillWidth: true
            text: qsTr("Or enter a window class. * matches any text.")
            wrapMode: Text.Wrap
            font.pixelSize: 12
            color: theme.colors.muted
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            InputBox {
                id: classBox
                objectName: "appClassBox"
                Layout.fillWidth: true
                placeholder: qsTr("Window class, e.g. steam_app_*")
                onAccepted: picker.accept(text)
                onCanceled: picker.close()
            }

            ActionButton {
                objectName: "appClassAdd"
                text: qsTr("Add")
                enabled: classBox.text.trim() !== ""
                onClicked: picker.accept(classBox.text)
            }
        }

        RowLayout {
            Layout.fillWidth: true

            Item { Layout.fillWidth: true }

            ActionButton {
                objectName: "appPickerCancel"
                text: qsTr("Cancel")
                onClicked: picker.close()
            }
        }
    }
}
