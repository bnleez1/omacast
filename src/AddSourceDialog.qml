import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dlg
    required property bool rightToLeft

    objectName: "addSourceDialog"
    anchors.centerIn: Overlay.overlay
    modal: true
    focus: true
    title: qsTr("Add Source")
    Material.roundedScale: theme.radius

    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.radius
    }

    property int chosenType: 4 // DesktopAudio by default
    property string chosenDeviceId: ""

    readonly property var sourceCatalog: [
        { type: 4, title: qsTr("Desktop Audio"), desc: qsTr("Capture system, browser, or lecture audio output") },
        { type: 1, title: qsTr("Window Capture"), desc: qsTr("Capture a specific open application window") },
        { type: 0, title: qsTr("Screen Capture"), desc: qsTr("Add another display monitor or screen region") },
        { type: 5, title: qsTr("Image Overlay"), desc: qsTr("Add a PNG, JPG, WebP, or SVG slide overlay") },
        { type: 6, title: qsTr("Media Clip"), desc: qsTr("Play a video or audio clip inside the scene") },
        { type: 7, title: qsTr("Text / Lower Third"), desc: qsTr("Add a styled title and subtitle banner") },
        { type: 2, title: qsTr("Webcam"), desc: qsTr("Add a picture-in-picture camera feed") },
        { type: 3, title: qsTr("Microphone"), desc: qsTr("Add a microphone input with 5-stage DSP filters") }
    ]

    function deviceModelForType(t) {
        if (t === 4) {
            const list = [{ id: "default_desktop", name: qsTr("Default Desktop (Auto)") }]
            for (const d of backend.devices.desktopOutputs)
                list.push({ id: d.id, name: d.name })
            return list
        }
        if (t === 3) {
            const list = [{ id: "auto_mic", name: qsTr("Default Microphone (Auto)") }]
            for (const d of backend.devices.audioInputs)
                list.push({ id: d.id, name: d.name })
            return list
        }
        if (t === 2) {
            const list = [{ id: "auto_camera", name: qsTr("Default Webcam (Auto)") }]
            for (const c of backend.devices.cameras)
                list.push({ id: c.id, name: c.name })
            return list
        }
        if (t === 0) {
            const list = [{ id: "auto_monitor", name: backend.autoMonitor
                                ? qsTr("Auto (%1)").arg(backend.autoMonitor)
                                : qsTr("Auto") }]
            for (const m of backend.monitors)
                list.push({ id: m.id, name: m.name })
            return list
        }
        if (t === 1) {
            const list = []
            for (const w of backend.windows)
                list.push({ id: w.id, name: w.name })
            if (list.length === 0)
                list.push({ id: "", name: qsTr("No other open windows detected") })
            return list
        }
        return []
    }

    function commitAdd() {
        const customName = nameField.text.trim()
        const t = chosenType
        if (t === 5) {
            dlg.close()
            backend.pickImageForSource(-1, -1, -1)
            return
        }
        if (t === 6) {
            dlg.close()
            backend.pickMediaForSource(-1, -1, -1)
            return
        }
        const dev = deviceCombo.visible ? String(deviceCombo.currentValue || "") : ""
        backend.scene.addSource(t, customName, dev, "", -1, -1)
        dlg.close()
    }

    onOpened: {
        nameField.text = ""
        chosenType = 4
        typeList.currentIndex = 0
    }

    contentItem: Item {
        implicitWidth: 520
        implicitHeight: 470
        LayoutMirroring.enabled: dlg.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 10

            ListView {
                id: typeList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 3
                model: dlg.sourceCatalog

                delegate: Rectangle {
                    required property int index
                    required property var modelData
                    width: typeList.width
                    height: 40
                    radius: Math.min(4, theme.radius)
                    color: dlg.chosenType === modelData.type ? theme.colors.selection : "transparent"

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 12
                        spacing: 0

                        Label {
                            Layout.fillWidth: true
                            text: modelData.title
                            font.bold: true
                            font.pixelSize: 13
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            text: modelData.desc
                            font.pixelSize: 11
                            color: theme.colors.muted
                            elide: Text.ElideRight
                        }
                    }

                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            dlg.chosenType = modelData.type
                            typeList.currentIndex = index
                        }
                        onDoubleClicked: {
                            dlg.chosenType = modelData.type
                            dlg.commitAdd()
                        }
                    }
                }
            }

            ComboBox {
                id: deviceCombo
                Layout.fillWidth: true
                Material.roundedScale: theme.radius
                visible: dlg.chosenType === 0 || dlg.chosenType === 1 || dlg.chosenType === 2 || dlg.chosenType === 3 || dlg.chosenType === 4
                model: dlg.deviceModelForType(dlg.chosenType)
                textRole: "name"
                valueRole: "id"
            }

            TextField {
                id: nameField
                Layout.fillWidth: true
                Material.roundedScale: theme.radius
                placeholderText: qsTr("Optional source label")
                onAccepted: dlg.commitAdd()
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Item { Layout.fillWidth: true }

                Button {
                    text: qsTr("Cancel")
                    Material.roundedScale: theme.radius
                    onClicked: dlg.close()
                }

                Button {
                    id: addConfirmBtn
                    text: (dlg.chosenType === 5 || dlg.chosenType === 6) ? qsTr("Choose File...") : qsTr("Add Source")
                    highlighted: true
                    Material.roundedScale: theme.radius
                    onClicked: dlg.commitAdd()
                    contentItem: Label {
                        text: addConfirmBtn.text
                        font: addConfirmBtn.font
                        color: theme.accentForeground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }
}
