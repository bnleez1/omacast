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

    function fmtHz(val) {
        void translator.language
        return qsTr("%1 Hz").arg(Math.round(Number(val)).toLocaleString(Qt.locale(), "f", 0))
    }

    function fmtPct(val) {
        void translator.language
        return qsTr("%1%").arg(Math.round(Number(val)).toLocaleString(Qt.locale(), "f", 0))
    }

    function fmtRatio(val) {
        void translator.language
        return qsTr("%1:1").arg(Number(val).toLocaleString(Qt.locale(), "f", 1))
    }

    function stageEnabled(idx) {
        if (!f)
            return false
        if (idx === 0) return Boolean(f.hpfEnabled)
        if (idx === 1) return Boolean(f.expanderEnabled)
        if (idx === 2) return Boolean(f.gateEnabled)
        if (idx === 3) return Boolean(f.suppressEnabled)
        if (idx === 4) return Boolean(f.eqEnabled)
        if (idx === 5) return Boolean(f.deesserEnabled)
        if (idx === 6) return Boolean(f.compEnabled)
        if (idx === 7) return Boolean(f.exciterEnabled)
        if (idx === 8) return Boolean(f.gainEnabled)
        return Boolean(f.limiterEnabled)
    }

    function toggleStage(idx, checked) {
        const keys = [
            "hpfEnabled", "expanderEnabled", "gateEnabled", "suppressEnabled", "eqEnabled",
            "deesserEnabled", "compEnabled", "exciterEnabled", "gainEnabled", "limiterEnabled"
        ]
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

            ComboBox {
                id: filterPresetCombo
                objectName: "filterPresetCombo"
                Layout.preferredWidth: 236
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                model: [
                    { label: qsTr("Broadcast Radio (OBS)"), id: "broadcast" },
                    { label: qsTr("FM Radio Studio (Full)"), id: "radio" },
                    { label: qsTr("Warm Podcast / Lecture"), id: "podcast" },
                    { label: qsTr("Noisy Room Rescue"), id: "noisy" },
                    { label: qsTr("Default Voice"), id: "voice" },
                    { label: qsTr("Flat (Off)"), id: "flat" }
                ]
                textRole: "label"
                valueRole: "id"
                currentIndex: {
                    const pid = drawer.f ? String(drawer.f.preset || "") : ""
                    for (let i = 0; i < model.length; ++i) {
                        if (model[i].id === pid)
                            return i
                    }
                    return -1
                }
                displayText: currentIndex >= 0 ? currentText : qsTr("Custom")
                onActivated: backend.scene.applyAudioFilterPreset("", String(currentValue))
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

            // Left: 10 broadcast pipeline stages
            ListView {
                id: stageList
                Layout.preferredWidth: 218
                Layout.fillHeight: true
                clip: true
                spacing: 1
                currentIndex: drawer.currentStage
                model: [
                    qsTr("High-Pass Filter"),
                    qsTr("Downward Expander"),
                    qsTr("Noise Gate"),
                    qsTr("Noise Suppression"),
                    qsTr("3-Band Equalizer"),
                    qsTr("De-Esser"),
                    qsTr("Compressor"),
                    qsTr("Broadcast Exciter"),
                    qsTr("Gain"),
                    qsTr("Limiter")
                ]

                delegate: Rectangle {
                    required property int index
                    required property string modelData
                    width: stageList.width
                    height: 28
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

                // 0: High-Pass Filter
                Item {
                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 8
                        FilterSliderRow {
                            labelText: qsTr("Cutoff Frequency")
                            paramKey: "hpfFreqHz"
                            minValue: 40; maxValue: 200; stepSize: 5
                            currentValue: Number(drawer.f.hpfFreqHz !== undefined ? drawer.f.hpfFreqHz : 80)
                            valueText: drawer.fmtHz(currentValue)
                        }
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("Cuts sub-bass desk thumps, HVAC rumble, and plosive mud before EQ and dynamics.")
                            font.pixelSize: 11
                            color: theme.colors.muted
                            wrapMode: Text.WordWrap
                        }
                        Item { Layout.fillHeight: true }
                    }
                }

                // 1: Downward Expander
                Item {
                    Flickable {
                        anchors.fill: parent
                        contentHeight: expCol.implicitHeight
                        clip: true
                        ColumnLayout {
                            id: expCol
                            width: parent.width
                            spacing: 4
                            FilterSliderRow {
                                labelText: qsTr("Threshold")
                                paramKey: "expanderThresholdDb"
                                minValue: -70; maxValue: 0; stepSize: 0.5
                                currentValue: Number(drawer.f.expanderThresholdDb !== undefined ? drawer.f.expanderThresholdDb : -38)
                                valueText: drawer.fmtDb(currentValue)
                            }
                            FilterSliderRow {
                                labelText: qsTr("Ratio")
                                paramKey: "expanderRatio"
                                minValue: 1.2; maxValue: 8.0; stepSize: 0.1
                                currentValue: Number(drawer.f.expanderRatio !== undefined ? drawer.f.expanderRatio : 2.5)
                                valueText: drawer.fmtRatio(currentValue)
                            }
                            FilterSliderRow {
                                labelText: qsTr("Max Reduction")
                                paramKey: "expanderRangeDb"
                                minValue: -40; maxValue: 0; stepSize: 1
                                currentValue: Number(drawer.f.expanderRangeDb !== undefined ? drawer.f.expanderRangeDb : -16)
                                valueText: drawer.fmtDb(currentValue)
                            }
                            FilterSliderRow {
                                labelText: qsTr("Attack Time")
                                paramKey: "expanderAttackMs"
                                minValue: 1; maxValue: 200; stepSize: 1
                                currentValue: Number(drawer.f.expanderAttackMs !== undefined ? drawer.f.expanderAttackMs : 10)
                                valueText: drawer.fmtMs(currentValue)
                            }
                            FilterSliderRow {
                                labelText: qsTr("Release Time")
                                paramKey: "expanderReleaseMs"
                                minValue: 20; maxValue: 1000; stepSize: 5
                                currentValue: Number(drawer.f.expanderReleaseMs !== undefined ? drawer.f.expanderReleaseMs : 140)
                                valueText: drawer.fmtMs(currentValue)
                            }
                        }
                    }
                }

                // 2: Noise Gate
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

                // 5: De-Esser
                Item {
                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 6
                        FilterSliderRow {
                            labelText: qsTr("Sibilance Freq")
                            paramKey: "deesserFreqHz"
                            minValue: 4000; maxValue: 10000; stepSize: 100
                            currentValue: Number(drawer.f.deesserFreqHz !== undefined ? drawer.f.deesserFreqHz : 6500)
                            valueText: drawer.fmtHz(currentValue)
                        }
                        FilterSliderRow {
                            labelText: qsTr("Threshold")
                            paramKey: "deesserThresholdDb"
                            minValue: -50; maxValue: 0; stepSize: 0.5
                            currentValue: Number(drawer.f.deesserThresholdDb !== undefined ? drawer.f.deesserThresholdDb : -26)
                            valueText: drawer.fmtDb(currentValue)
                        }
                        FilterSliderRow {
                            labelText: qsTr("Reduction")
                            paramKey: "deesserAmountDb"
                            minValue: 0; maxValue: 18; stepSize: 0.5
                            currentValue: Number(drawer.f.deesserAmountDb !== undefined ? drawer.f.deesserAmountDb : 8)
                            valueText: drawer.fmtDb(currentValue)
                        }
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("Dynamically tames harsh 's' and 'sh' sibilance while keeping vocals bright and clear.")
                            font.pixelSize: 11
                            color: theme.colors.muted
                            wrapMode: Text.WordWrap
                        }
                        Item { Layout.fillHeight: true }
                    }
                }

                // 6: Compressor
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

                // 7: Broadcast Exciter
                Item {
                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 8
                        FilterSliderRow {
                            labelText: qsTr("Warmth (Low)")
                            paramKey: "exciterWarmth"
                            minValue: 0; maxValue: 100; stepSize: 1
                            currentValue: Number(drawer.f.exciterWarmth !== undefined ? drawer.f.exciterWarmth : 25)
                            valueText: drawer.fmtPct(currentValue)
                        }
                        FilterSliderRow {
                            labelText: qsTr("Air (Presence)")
                            paramKey: "exciterAir"
                            minValue: 0; maxValue: 100; stepSize: 1
                            currentValue: Number(drawer.f.exciterAir !== undefined ? drawer.f.exciterAir : 20)
                            valueText: drawer.fmtPct(currentValue)
                        }
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("APHEX-style harmonic warmth and upper-air sheen for authoritative FM broadcast presence.")
                            font.pixelSize: 11
                            color: theme.colors.muted
                            wrapMode: Text.WordWrap
                        }
                        Item { Layout.fillHeight: true }
                    }
                }

                // 8: Gain
                Item {
                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 8
                        FilterSliderRow {
                            labelText: qsTr("Gain")
                            paramKey: "gainDb"
                            minValue: -30; maxValue: 30; stepSize: 0.5
                            currentValue: Number(drawer.f.gainDb !== undefined ? drawer.f.gainDb : 0.0)
                            valueText: drawer.fmtDb(currentValue)
                        }
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("Clean broadcast make-up gain applied before the lookahead brickwall limiter.")
                            font.pixelSize: 11
                            color: theme.colors.muted
                            wrapMode: Text.WordWrap
                        }
                        Item { Layout.fillHeight: true }
                    }
                }

                // 6: Limiter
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
