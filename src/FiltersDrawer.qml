import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: drawer
    required property bool rightToLeft
    signal closeRequested()

    property int currentStage: 0
    readonly property var f: backend.scene.selectedFilters
    readonly property double meterLevel: backend.scene.selectedAudioLevelDb
    readonly property double meterPeak: backend.scene.selectedAudioPeakDb
    readonly property bool gateOpen: backend.scene.selectedAudioGateOpen

    color: theme.background
    border.color: theme.colors.selection
    border.width: 1
    radius: Math.min(4, theme.radius)

    function fmtDb(val) {
        void translator.language
        return qsTr("%1 dB").arg(Number(val).toLocaleString(Qt.locale(), "f", 1))
    }

    function fmtMs(val) {
        void translator.language
        return qsTr("%1 ms").arg(Math.round(Number(val)).toLocaleString(Qt.locale(), "f", 0))
    }

    function fmtRatio(val) {
        void translator.language
        return qsTr("%1:1").arg(Number(val).toLocaleString(Qt.locale(), "f", 1))
    }

    function stageEnabled(idx) {
        if (!f)
            return false
        if (idx === 0) return Boolean(f.gateEnabled)
        if (idx === 1) return Boolean(f.suppressEnabled)
        if (idx === 2) return Boolean(f.eqEnabled)
        if (idx === 3) return Boolean(f.compEnabled)
        return Boolean(f.limiterEnabled)
    }

    function toggleStage(idx, checked) {
        const keys = ["gateEnabled", "suppressEnabled", "eqEnabled", "compEnabled", "limiterEnabled"]
        backend.scene.setAudioFilterParam("", keys[idx], checked)
    }

    component FilterSliderRow: RowLayout {
        id: rowRoot
        required property string labelText
        required property string paramKey
        required property real minValue
        required property real maxValue
        required property real stepSize
        required property real currentValue
        required property string valueText

        Layout.fillWidth: true
        implicitHeight: 32
        spacing: 10

        Label {
            Layout.preferredWidth: 140
            text: rowRoot.labelText
            elide: Text.ElideRight
            font.pixelSize: 12
        }

        Slider {
            id: paramSlider
            Layout.fillWidth: true
            implicitHeight: 28
            from: rowRoot.minValue
            to: rowRoot.maxValue
            stepSize: rowRoot.stepSize
            focusPolicy: Qt.NoFocus
            onMoved: backend.scene.setAudioFilterParam("", rowRoot.paramKey, value)

            Binding {
                target: paramSlider
                property: "value"
                value: rowRoot.currentValue
                when: !paramSlider.pressed
            }
        }

        Label {
            Layout.preferredWidth: 74
            horizontalAlignment: Text.AlignRight
            text: rowRoot.valueText
            font.pixelSize: 12
            font.family: "monospace"
            color: theme.colors.muted
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 10
        spacing: 8

        // Header strip
        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            Label {
                text: qsTr("Audio Filters — %1").arg(f.sourceName || qsTr("Microphone"))
                font.bold: true
                font.pixelSize: 13
                elide: Text.ElideRight
                Layout.fillWidth: true
            }

            // Compact live dB meter + gate indicator
            Rectangle {
                Layout.preferredWidth: 150
                Layout.preferredHeight: 20
                radius: Math.min(4, theme.radius)
                color: theme.colors.selection

                Rectangle {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.margins: 2
                    width: Math.max(2, (parent.width - 4) * Math.max(0.0, Math.min(1.0, (drawer.meterLevel + 60.0) / 60.0)))
                    radius: Math.min(3, theme.radius)
                    color: drawer.meterPeak > -6.0 ? theme.colors.red
                         : (drawer.meterLevel > -18.0 ? theme.colors.yellow : theme.colors.green)
                }

                Label {
                    anchors.centerIn: parent
                    text: drawer.fmtDb(drawer.meterLevel)
                    font.pixelSize: 10
                    font.bold: true
                    color: "#ffffff"
                }
            }

            Label {
                text: drawer.gateOpen ? qsTr("Gate Open") : qsTr("Gated")
                font.pixelSize: 11
                color: drawer.gateOpen ? theme.colors.green : theme.colors.muted
            }

            Switch {
                id: masterFilterSwitch
                text: qsTr("Chain Active")
                checked: Boolean(f.filtersEnabled)
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onToggled: backend.scene.setAudioFiltersEnabled("", checked)
            }

            Button {
                text: qsTr("Reset Voice Preset")
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: backend.scene.resetAudioFiltersToVoicePreset("")
            }

            Button {
                id: doneFiltersBtn
                text: qsTr("Done")
                highlighted: true
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: drawer.closeRequested()
                contentItem: Label {
                    text: doneFiltersBtn.text
                    font: doneFiltersBtn.font
                    color: theme.accentForeground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: theme.colors.selection
        }

        // Two-pane filters editor
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 12

            // Left: 5 pipeline stages
            ListView {
                id: stageList
                Layout.preferredWidth: 218
                Layout.fillHeight: true
                clip: true
                spacing: 3
                currentIndex: drawer.currentStage
                model: [
                    qsTr("Noise Gate"),
                    qsTr("Noise Suppression"),
                    qsTr("3-Band Equalizer"),
                    qsTr("Compressor"),
                    qsTr("Limiter")
                ]

                delegate: Rectangle {
                    required property int index
                    required property string modelData
                    width: stageList.width
                    height: 38
                    radius: Math.min(4, theme.radius)
                    color: drawer.currentStage === index ? theme.colors.selection : "transparent"

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 6
                        anchors.rightMargin: 8
                        spacing: 6

                        CheckBox {
                            checked: drawer.stageEnabled(index)
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: theme.radius
                            onToggled: drawer.toggleStage(index, checked)
                        }

                        Label {
                            Layout.fillWidth: true
                            text: modelData
                            font.pixelSize: 12
                            font.bold: drawer.currentStage === index
                            elide: Text.ElideRight
                        }
                    }

                    MouseArea {
                        anchors.fill: parent
                        anchors.leftMargin: 42
                        onClicked: drawer.currentStage = index
                    }
                }
            }

            Rectangle {
                Layout.preferredWidth: 1
                Layout.fillHeight: true
                color: theme.colors.selection
            }

            // Right: Parameter stack
            StackLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: drawer.currentStage

                // 0: Noise Gate
                Item {
                    Flickable {
                        anchors.fill: parent
                        contentHeight: gateCol.implicitHeight
                        clip: true
                        ColumnLayout {
                            id: gateCol
                            width: parent.width
                            spacing: 4
                            FilterSliderRow {
                                labelText: qsTr("Close Threshold")
                                paramKey: "gateCloseDb"
                                minValue: -96; maxValue: 0; stepSize: 0.5
                                currentValue: Number(drawer.f.gateCloseDb !== undefined ? drawer.f.gateCloseDb : -40)
                                valueText: drawer.fmtDb(currentValue)
                            }
                            FilterSliderRow {
                                labelText: qsTr("Open Threshold")
                                paramKey: "gateOpenDb"
                                minValue: -96; maxValue: 0; stepSize: 0.5
                                currentValue: Number(drawer.f.gateOpenDb !== undefined ? drawer.f.gateOpenDb : -35)
                                valueText: drawer.fmtDb(currentValue)
                            }
                            FilterSliderRow {
                                labelText: qsTr("Attack Time")
                                paramKey: "gateAttackMs"
                                minValue: 1; maxValue: 500; stepSize: 1
                                currentValue: Number(drawer.f.gateAttackMs !== undefined ? drawer.f.gateAttackMs : 25)
                                valueText: drawer.fmtMs(currentValue)
                            }
                            FilterSliderRow {
                                labelText: qsTr("Hold Time")
                                paramKey: "gateHoldMs"
                                minValue: 0; maxValue: 2000; stepSize: 5
                                currentValue: Number(drawer.f.gateHoldMs !== undefined ? drawer.f.gateHoldMs : 200)
                                valueText: drawer.fmtMs(currentValue)
                            }
                            FilterSliderRow {
                                labelText: qsTr("Release Time")
                                paramKey: "gateReleaseMs"
                                minValue: 5; maxValue: 2000; stepSize: 5
                                currentValue: Number(drawer.f.gateReleaseMs !== undefined ? drawer.f.gateReleaseMs : 150)
                                valueText: drawer.fmtMs(currentValue)
                            }
                        }
                    }
                }

                // 1: Noise Suppression
                Item {
                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 10
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 10
                            Label {
                                Layout.preferredWidth: 140
                                text: qsTr("Method")
                                font.pixelSize: 12
                            }
                            ComboBox {
                                id: suppressMethodCombo
                                Layout.fillWidth: true
                                Material.roundedScale: theme.radius
                                focusPolicy: Qt.NoFocus
                                model: [
                                    { label: qsTr("Speex (Low CPU)"), id: "speex" },
                                    { label: qsTr("RNNoise (Neural Speech)"), id: "rnnoise" }
                                ]
                                textRole: "label"
                                valueRole: "id"
                                currentIndex: (drawer.f.suppressMethod === "rnnoise") ? 1 : 0
                                onActivated: backend.scene.setAudioFilterParam("", "suppressMethod", currentValue)
                            }
                        }
                        FilterSliderRow {
                            enabled: (drawer.f.suppressMethod !== "rnnoise")
                            labelText: qsTr("Suppression Level")
                            paramKey: "suppressDb"
                            minValue: -60; maxValue: -5; stepSize: 1
                            currentValue: Number(drawer.f.suppressDb !== undefined ? drawer.f.suppressDb : -30)
                            valueText: drawer.fmtDb(currentValue)
                        }
                        Item { Layout.fillHeight: true }
                    }
                }

                // 2: 3-Band Equalizer
                Item {
                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 6
                        FilterSliderRow {
                            labelText: qsTr("Low (100 Hz)")
                            paramKey: "eqLowDb"
                            minValue: -20; maxValue: 20; stepSize: 0.5
                            currentValue: Number(drawer.f.eqLowDb !== undefined ? drawer.f.eqLowDb : 2.0)
                            valueText: drawer.fmtDb(currentValue)
                        }
                        FilterSliderRow {
                            labelText: qsTr("Mid (1 kHz)")
                            paramKey: "eqMidDb"
                            minValue: -20; maxValue: 20; stepSize: 0.5
                            currentValue: Number(drawer.f.eqMidDb !== undefined ? drawer.f.eqMidDb : 0.0)
                            valueText: drawer.fmtDb(currentValue)
                        }
                        FilterSliderRow {
                            labelText: qsTr("High (5 kHz)")
                            paramKey: "eqHighDb"
                            minValue: -20; maxValue: 20; stepSize: 0.5
                            currentValue: Number(drawer.f.eqHighDb !== undefined ? drawer.f.eqHighDb : 0.0)
                            valueText: drawer.fmtDb(currentValue)
                        }
                        Item { Layout.fillHeight: true }
                    }
                }

                // 3: Compressor
                Item {
                    Flickable {
                        anchors.fill: parent
                        contentHeight: compCol.implicitHeight
                        clip: true
                        ColumnLayout {
                            id: compCol
                            width: parent.width
                            spacing: 4
                            FilterSliderRow {
                                labelText: qsTr("Threshold")
                                paramKey: "compThresholdDb"
                                minValue: -60; maxValue: 0; stepSize: 0.5
                                currentValue: Number(drawer.f.compThresholdDb !== undefined ? drawer.f.compThresholdDb : -18.0)
                                valueText: drawer.fmtDb(currentValue)
                            }
                            FilterSliderRow {
                                labelText: qsTr("Ratio")
                                paramKey: "compRatio"
                                minValue: 1.0; maxValue: 32.0; stepSize: 0.5
                                currentValue: Number(drawer.f.compRatio !== undefined ? drawer.f.compRatio : 4.0)
                                valueText: drawer.fmtRatio(currentValue)
                            }
                            FilterSliderRow {
                                labelText: qsTr("Attack Time")
                                paramKey: "compAttackMs"
                                minValue: 1; maxValue: 500; stepSize: 1
                                currentValue: Number(drawer.f.compAttackMs !== undefined ? drawer.f.compAttackMs : 6)
                                valueText: drawer.fmtMs(currentValue)
                            }
                            FilterSliderRow {
                                labelText: qsTr("Release Time")
                                paramKey: "compReleaseMs"
                                minValue: 1; maxValue: 1000; stepSize: 5
                                currentValue: Number(drawer.f.compReleaseMs !== undefined ? drawer.f.compReleaseMs : 60)
                                valueText: drawer.fmtMs(currentValue)
                            }
                            FilterSliderRow {
                                labelText: qsTr("Output Gain")
                                paramKey: "compOutputGainDb"
                                minValue: -32; maxValue: 32; stepSize: 0.5
                                currentValue: Number(drawer.f.compOutputGainDb !== undefined ? drawer.f.compOutputGainDb : 7.0)
                                valueText: drawer.fmtDb(currentValue)
                            }
                        }
                    }
                }

                // 4: Limiter
                Item {
                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 8
                        FilterSliderRow {
                            labelText: qsTr("Threshold")
                            paramKey: "limiterThresholdDb"
                            minValue: -60; maxValue: 0; stepSize: 0.5
                            currentValue: Number(drawer.f.limiterThresholdDb !== undefined ? drawer.f.limiterThresholdDb : -6.0)
                            valueText: drawer.fmtDb(currentValue)
                        }
                        FilterSliderRow {
                            labelText: qsTr("Release Time")
                            paramKey: "limiterReleaseMs"
                            minValue: 1; maxValue: 1000; stepSize: 5
                            currentValue: Number(drawer.f.limiterReleaseMs !== undefined ? drawer.f.limiterReleaseMs : 60)
                            valueText: drawer.fmtMs(currentValue)
                        }
                        Item { Layout.fillHeight: true }
                    }
                }
            }
        }
    }
}
