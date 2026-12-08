import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dlg
    required property bool rightToLeft

    objectName: "settingsDialog"
    anchors.centerIn: Overlay.overlay
    modal: true
    focus: true
    title: qsTr("Studio Settings")
    Material.roundedScale: theme.radius

    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection
        radius: theme.radius
    }

    contentItem: Item {
        implicitWidth: 460
        implicitHeight: settingsCol.implicitHeight
        LayoutMirroring.enabled: dlg.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            id: settingsCol
            width: parent.width
            spacing: 12

            Label {
                text: qsTr("Recordings Folder")
                font.pixelSize: 12
                color: theme.colors.muted
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Label {
                    Layout.fillWidth: true
                    text: backend.scene.outputDir
                    elide: Text.ElideMiddle
                    padding: 8
                    background: Rectangle {
                        color: theme.colors.selection
                        radius: Math.min(4, theme.radius)
                    }
                }

                Button {
                    text: qsTr("Browse...")
                    Material.roundedScale: theme.radius
                    onClicked: backend.chooseOutputDirectory()
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Label {
                    Layout.preferredWidth: 120
                    text: qsTr("Resolution")
                }

                ComboBox {
                    Layout.fillWidth: true
                    Material.roundedScale: theme.radius
                    model: [
                        "1920x1080 (1080p)",
                        "1280x720 (720p)"
                    ]
                    currentIndex: backend.scene.canvasHeight === 720 ? 1 : 0
                    onActivated: function(idx) {
                        if (idx === 1)
                            backend.scene.setResolution(1280, 720)
                        else
                            backend.scene.setResolution(1920, 1080)
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Label {
                    Layout.preferredWidth: 120
                    text: qsTr("Frame Rate")
                }

                ComboBox {
                    Layout.fillWidth: true
                    Material.roundedScale: theme.radius
                    model: [
                        { label: qsTr("60 FPS"), fps: 60 },
                        { label: qsTr("30 FPS"), fps: 30 }
                    ]
                    textRole: "label"
                    valueRole: "fps"
                    currentIndex: backend.scene.fps <= 30 ? 1 : 0
                    onActivated: backend.scene.setFps(Number(currentValue))
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Label {
                    Layout.preferredWidth: 120
                    text: qsTr("Video Encoder")
                }

                ComboBox {
                    Layout.fillWidth: true
                    Material.roundedScale: theme.radius
                    model: [
                        { label: qsTr("Auto (VA-API / x264)"), id: "auto" },
                        { label: qsTr("Hardware VA-API (H.264)"), id: "vaapi" },
                        { label: qsTr("Software x264"), id: "x264" }
                    ]
                    textRole: "label"
                    valueRole: "id"
                    currentIndex: backend.scene.encoder === "vaapi" ? 1 : (backend.scene.encoder === "x264" ? 2 : 0)
                    onActivated: backend.scene.setEncoder(String(currentValue))
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Label {
                    Layout.preferredWidth: 120
                    text: qsTr("Audio Loudness")
                }

                ComboBox {
                    objectName: "loudnessCombo"
                    Layout.fillWidth: true
                    Material.roundedScale: theme.radius
                    model: [
                        { label: qsTr("-14 LUFS (Streaming / YouTube)"), lufs: -14 },
                        { label: qsTr("-16 LUFS (Podcast / Lecture)"), lufs: -16 },
                        { label: qsTr("-23 LUFS (Broadcast EBU R128)"), lufs: -23 },
                        { label: qsTr("Off (Raw Mix)"), lufs: 0 }
                    ]
                    textRole: "label"
                    valueRole: "lufs"
                    currentIndex: backend.scene.targetLufs === 0 ? 3
                                : (backend.scene.targetLufs === -16 ? 1
                                : (backend.scene.targetLufs === -23 ? 2 : 0))
                    onActivated: backend.scene.setTargetLufs(Number(currentValue))
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Item { Layout.fillWidth: true }

                Button {
                    id: closeSettingsBtn
                    text: qsTr("Close")
                    highlighted: true
                    Material.roundedScale: theme.radius
                    onClicked: dlg.close()
                    contentItem: Label {
                        text: closeSettingsBtn.text
                        font: closeSettingsBtn.font
                        color: theme.accentForeground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }
}
