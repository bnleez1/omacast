import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1240
    height: 800
    minimumWidth: 920
    minimumHeight: 620
    visible: true
    title: "Omacast"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    property bool filtersOpen: false
    property real sidebarWidth: 310
    property real mixerHeight: 148
    property real filtersHeight: 388
    readonly property var sel: backend.scene.selectedSource
    readonly property int selIndex: backend.scene.selectedIndex
    readonly property bool selValid: Boolean(sel && sel.id !== undefined)
    readonly property int selType: selValid ? Number(sel.type) : -1

    // Disable single-key shortcuts while any dialog/popup is open or a text field has focus.
    readonly property bool textInputActive: (win.activeFocusItem instanceof TextField) || (win.activeFocusItem instanceof TextEdit)
    readonly property bool typing: addDialog.opened || settingsDialog.opened || quitDialog.opened || help.opened || textInputActive

    component CompactButton: Button {
        id: cbtn
        topInset: 0
        bottomInset: 0
        leftInset: 0
        rightInset: 0
        topPadding: 4
        bottomPadding: 4
        leftPadding: 8
        rightPadding: 8
        implicitHeight: 28
        focusPolicy: Qt.NoFocus
        Material.roundedScale: theme.radius
        contentItem: Label {
            text: cbtn.text
            font.pixelSize: 11
            font.bold: true
            color: cbtn.enabled ? theme.foreground : theme.colors.muted
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }

    // Keep preview live while the window is visible (even unfocused on a second monitor);
    // only pause when minimized or hidden.
    onVisibilityChanged: backend.setPreviewActive(visibility !== Window.Hidden && visibility !== Window.Minimized)

    // Tell the capture side which monitor this window is on, so "Auto" picks a different one.
    readonly property string ownScreen: screen ? screen.name : ""
    onOwnScreenChanged: backend.setOwnScreen(ownScreen)
    Component.onCompleted: backend.setOwnScreen(ownScreen)

    onClosing: function(close) {
        if (backend.recording || backend.paused || backend.streaming) {
            close.accepted = false
            quitDialog.open()
            return
        }
        backend.scene.save()
    }

    function fmtDb(val) {
        void translator.language
        return qsTr("%1 dB").arg(Number(val).toLocaleString(Qt.locale(), "f", 1))
    }

    function fmtPct(val) {
        void translator.language
        return qsTr("%1%").arg(Math.round(Number(val) * 100).toLocaleString(Qt.locale(), "f", 0))
    }

    function presetLabel(id) {
        void translator.language
        if (id === "broadcast") return qsTr("Broadcast Radio (OBS)")
        if (id === "radio") return qsTr("FM Radio Studio (Full)")
        if (id === "podcast") return qsTr("Warm Podcast / Lecture")
        if (id === "noisy") return qsTr("Noisy Room Rescue")
        if (id === "voice") return qsTr("Default Voice")
        if (id === "flat") return qsTr("Flat (Off)")
        return qsTr("Custom")
    }

    function typeTag(t) {
        if (t === 0) return qsTr("SCR")
        if (t === 1) return qsTr("WIN")
        if (t === 2) return qsTr("CAM")
        if (t === 3) return qsTr("MIC")
        if (t === 4) return qsTr("SYS")
        if (t === 5) return qsTr("IMG")
        if (t === 6) return qsTr("MED")
        return qsTr("TXT")
    }

    function inspectorDeviceModel(t) {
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
                list.push({ id: "", name: qsTr("No open windows detected") })
            return list
        }
        if (t === 2) {
            const list = [{ id: "auto_camera", name: qsTr("Default Webcam (Auto)") }]
            for (const c of backend.devices.cameras)
                list.push({ id: c.id, name: c.name })
            return list
        }
        if (t === 3) {
            const list = [{ id: "auto_mic", name: qsTr("Default Microphone (Auto)") }]
            for (const d of backend.devices.audioInputs)
                list.push({ id: d.id, name: d.name })
            return list
        }
        if (t === 4) {
            const list = [{ id: "default_desktop", name: qsTr("Default Desktop (Auto)") }]
            for (const d of backend.devices.desktopOutputs)
                list.push({ id: d.id, name: d.name })
            return list
        }
        return []
    }

    // Which monitor a Screen Capture source records, for the Sources list.
    function screenTargetText(deviceId) {
        void translator.language
        if (!deviceId || deviceId === "auto_monitor")
            return backend.autoMonitor ? qsTr("Auto: %1").arg(backend.autoMonitor) : qsTr("Auto")
        return deviceId
    }

    function inspectorWorkspaceModel(deviceId, currentWs) {
        void translator.language
        const list = [{ id: 0, name: qsTr("Current (No Switch)") }]
        let targetMon = deviceId
        if (!targetMon || targetMon === "auto_monitor")
            targetMon = backend.autoMonitor
        let monIdx = 0
        for (let i = 0; i < backend.monitors.length; ++i) {
            if (backend.monitors[i].id === targetMon) {
                monIdx = i
                break
            }
        }
        const base = monIdx * 10
        let hasCurrent = (currentWs <= 0)
        for (let ws = 1; ws <= 10; ++ws) {
            const wsId = base + ws
            if (wsId === currentWs)
                hasCurrent = true
            list.push({
                id: wsId,
                name: base > 0 ? qsTr("Workspace %1 (ID %2)").arg(ws).arg(wsId)
                               : qsTr("Workspace %1").arg(ws)
            })
        }
        if (!hasCurrent && currentWs > 0)
            list.push({ id: currentWs, name: qsTr("Workspace %1").arg(currentWs) })
        return list
    }

    function findComboIndex(modelList, id) {
        for (let i = 0; i < modelList.length; ++i) {
            if (modelList[i].id === id)
                return i
        }
        return 0
    }

    function requestQuit() {
        if (backend.recording || backend.paused || backend.streaming)
            quitDialog.open()
        else {
            backend.scene.save()
            Qt.quit()
        }
    }

    Shortcut { sequence: "Space"; enabled: !win.typing && !backend.finalizing && !backend.streaming; onActivated: backend.toggleRecordPause() }
    Shortcut { sequence: "S"; enabled: !win.typing && (backend.recording || backend.paused || backend.streaming); onActivated: backend.stopRecording() }
    Shortcut {
        sequence: "M"
        enabled: !win.typing
        onActivated: {
            if (win.selValid && win.sel.hasAudio)
                backend.scene.toggleMuted(win.selIndex)
            else {
                const aid = backend.scene.selectedAudioSourceId
                if (aid !== "") {
                    for (let i = 0; i < backend.scene.count; ++i) {
                        if (backend.scene.data(backend.scene.index(i, 0), Qt.UserRole + 1) === aid) {
                            backend.scene.toggleMuted(i)
                            break
                        }
                    }
                }
            }
        }
    }
    Shortcut { sequence: "F"; enabled: !win.typing; onActivated: win.filtersOpen = !win.filtersOpen }
    Shortcut { sequence: "A"; enabled: !win.typing; onActivated: addDialog.open() }
    Shortcut { sequence: "V"; enabled: !win.typing && win.selValid; onActivated: backend.scene.toggleVisible(win.selIndex) }
    Shortcut { sequence: "L"; enabled: !win.typing && win.selValid && win.sel.hasVisual; onActivated: backend.scene.toggleLocked(win.selIndex) }
    Shortcut { sequence: "Delete"; enabled: !win.typing && win.selValid && backend.scene.count > 1; onActivated: backend.scene.removeSource(win.selIndex) }
    Shortcut { sequence: "Ctrl+,"; enabled: !addDialog.opened && !quitDialog.opened; onActivated: settingsDialog.open() }
    Shortcut { sequence: "?"; enabled: !addDialog.opened && !settingsDialog.opened && !quitDialog.opened && !win.textInputActive; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "F1"; enabled: !addDialog.opened && !settingsDialog.opened && !quitDialog.opened; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Escape"
        enabled: !addDialog.opened && !settingsDialog.opened && !quitDialog.opened && !help.opened && win.filtersOpen
        onActivated: win.filtersOpen = false
    }
    Shortcut { sequence: "1"; enabled: !win.typing && backend.scene.sceneCount > 1; onActivated: backend.scene.setActiveSceneIndex(0) }
    Shortcut { sequence: "2"; enabled: !win.typing && backend.scene.sceneCount > 1; onActivated: backend.scene.setActiveSceneIndex(1) }
    Shortcut { sequence: "3"; enabled: !win.typing && backend.scene.sceneCount > 2; onActivated: backend.scene.setActiveSceneIndex(2) }
    Shortcut { sequence: "4"; enabled: !win.typing && backend.scene.sceneCount > 3; onActivated: backend.scene.setActiveSceneIndex(3) }
    Shortcut { sequence: "5"; enabled: !win.typing && backend.scene.sceneCount > 4; onActivated: backend.scene.setActiveSceneIndex(4) }
    Shortcut { sequence: "6"; enabled: !win.typing && backend.scene.sceneCount > 5; onActivated: backend.scene.setActiveSceneIndex(5) }
    Shortcut { sequence: "7"; enabled: !win.typing && backend.scene.sceneCount > 6; onActivated: backend.scene.setActiveSceneIndex(6) }
    Shortcut { sequence: "8"; enabled: !win.typing && backend.scene.sceneCount > 7; onActivated: backend.scene.setActiveSceneIndex(7) }
    Shortcut { sequence: "9"; enabled: !win.typing && backend.scene.sceneCount > 8; onActivated: backend.scene.setActiveSceneIndex(8) }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: win.requestQuit() }
    Shortcut { sequence: "Ctrl+Q"; onActivated: win.requestQuit() }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Top Studio Toolbar
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 54
                color: theme.colors.lighter_background || theme.background

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 14
                    spacing: 10

                    Rectangle {
                        Layout.preferredWidth: 10
                        Layout.preferredHeight: 10
                        radius: 5
                        color: (backend.recording || backend.streaming) ? theme.colors.red
                             : (backend.paused ? theme.colors.yellow : theme.accent)
                    }

                    Label {
                        text: "Omacast"
                        font.bold: true
                        font.pixelSize: 16
                    }

                    Rectangle {
                        radius: Math.min(4, theme.radius)
                        color: (backend.recording || backend.streaming) ? Qt.rgba(theme.colors.red.r, theme.colors.red.g, theme.colors.red.b, 0.18)
                             : (backend.paused ? Qt.rgba(theme.colors.yellow.r, theme.colors.yellow.g, theme.colors.yellow.b, 0.18)
                                               : theme.colors.selection)
                        Layout.preferredWidth: statusLabel.implicitWidth + 20
                        Layout.preferredHeight: 28

                        Label {
                            id: statusLabel
                            anchors.centerIn: parent
                            text: backend.statusText
                            font.bold: true
                            font.pixelSize: 12
                            color: (backend.recording || backend.streaming) ? theme.colors.red
                                 : (backend.paused ? theme.colors.yellow : theme.foreground)
                        }
                    }

                    Label {
                        text: {
                            void translator.language
                            return qsTr("%1x%2 · %3 FPS").arg(backend.scene.canvasWidth).arg(backend.scene.canvasHeight).arg(backend.scene.fps)
                        }
                        font.pixelSize: 12
                        color: theme.colors.muted
                    }

                    Item { Layout.fillWidth: true }

                    Button {
                        visible: backend.hasNewRecording && !backend.recording && !backend.paused && !backend.streaming
                        text: qsTr("Open")
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: theme.radius
                        onClicked: backend.openLastRecording()
                    }

                    Button {
                        visible: backend.hasNewRecording && !backend.recording && !backend.paused && !backend.streaming
                        text: qsTr("Trim")
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: theme.radius
                        onClicked: backend.trimLastRecording()
                    }

                    Button {
                        id: streamButton
                        objectName: "streamButton"
                        text: backend.streaming ? qsTr("End Stream") : qsTr("Go Live")
                        enabled: !backend.finalizing && !backend.recording && !backend.paused
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: theme.radius
                        onClicked: {
                            if (!backend.streaming
                                && (backend.scene.streamKey.trim() === "" || backend.scene.streamServerUrl.trim() === "")) {
                                settingsDialog.openForStreamSetup()
                                return
                            }
                            backend.toggleStream()
                        }
                    }

                    Button {
                        id: recordButton
                        objectName: "recordButton"
                        text: backend.recording ? qsTr("Pause") : (backend.paused ? qsTr("Resume") : qsTr("Record"))
                        enabled: !backend.finalizing && !backend.streaming
                        highlighted: true
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: theme.radius
                        onClicked: backend.toggleRecordPause()
                        contentItem: Label {
                            text: recordButton.text
                            font: recordButton.font
                            color: theme.accentForeground
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }

                    Button {
                        id: stopButton
                        objectName: "stopButton"
                        text: qsTr("Stop")
                        enabled: backend.recording || backend.paused || backend.streaming
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: theme.radius
                        onClicked: backend.stopRecording()
                    }

                    Button {
                        text: qsTr("Settings")
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: theme.radius
                        onClicked: settingsDialog.open()
                    }

                    CompactButton {
                        objectName: "helpButton"
                        text: "?"
                        Layout.preferredWidth: 36
                        Layout.preferredHeight: 36
                        onClicked: help.opened ? help.close() : help.open()
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: theme.colors.selection
            }

            // Dismissible notice banner
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 36
                visible: backend.noticeMessage !== ""
                color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.14)

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 14
                    spacing: 10

                    Label {
                        Layout.fillWidth: true
                        Layout.alignment: Qt.AlignVCenter
                        text: backend.noticeMessage
                        font.pixelSize: 12
                        elide: Text.ElideRight
                    }

                    CompactButton {
                        Layout.alignment: Qt.AlignVCenter
                        Layout.preferredHeight: 26
                        leftPadding: 12
                        rightPadding: 12
                        text: qsTr("Dismiss")
                        onClicked: backend.clearNotice()
                    }
                }
            }

            // Main Studio Split
            RowLayout {
                id: mainStudioRow
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                // Left Sidebar: Sources + Contextual Inspector
                Rectangle {
                    Layout.preferredWidth: win.sidebarWidth
                    Layout.minimumWidth: 240
                    Layout.maximumWidth: 520
                    Layout.fillHeight: true
                    color: theme.colors.lighter_background || theme.background

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 8

                        // Scenes selector (OBS Studio-style multi-scene switcher)
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Label {
                                text: qsTr("Scenes")
                                font.bold: true
                                font.pixelSize: 13
                                Layout.fillWidth: true
                            }

                            CompactButton {
                                objectName: "duplicateSceneButton"
                                text: qsTr("Dup")
                                onClicked: backend.scene.addScene("", true)
                            }

                            CompactButton {
                                objectName: "addSceneButton"
                                text: qsTr("+ Scene")
                                onClicked: backend.scene.addScene("", false)
                            }
                        }

                        ListView {
                            id: scenesList
                            objectName: "scenesList"
                            property int editingIndex: -1
                            Layout.fillWidth: true
                            Layout.preferredHeight: Math.min(108, Math.max(34, backend.scene.sceneCount * 36))
                            clip: true
                            spacing: 3
                            model: backend.scene.scenes
                            currentIndex: backend.scene.activeSceneIndex

                            delegate: Rectangle {
                                required property int index
                                required property var modelData
                                readonly property bool isActive: index === backend.scene.activeSceneIndex
                                readonly property bool isEditing: scenesList.editingIndex === index

                                width: scenesList.width
                                height: 33
                                radius: Math.min(4, theme.radius)
                                color: isActive ? theme.colors.selection : "transparent"

                                MouseArea {
                                    anchors.fill: parent
                                    visible: !isEditing
                                    onClicked: {
                                        scenesList.editingIndex = -1
                                        backend.scene.setActiveSceneIndex(index)
                                    }
                                    onDoubleClicked: {
                                        backend.scene.setActiveSceneIndex(index)
                                        scenesList.editingIndex = index
                                    }
                                }

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 8
                                    anchors.rightMargin: 6
                                    spacing: 4

                                    Rectangle {
                                        width: 6
                                        height: 6
                                        radius: 3
                                        color: isActive ? theme.accent : theme.colors.muted
                                        opacity: isActive ? 1.0 : 0.4
                                    }

                                    Label {
                                        visible: !isEditing
                                        Layout.fillWidth: true
                                        text: String(modelData.name || "")
                                        font.pixelSize: 12
                                        font.bold: isActive
                                        elide: Text.ElideRight
                                    }

                                    TextField {
                                        id: sceneRenameField
                                        visible: isEditing
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 26
                                        topPadding: 2
                                        bottomPadding: 2
                                        font.pixelSize: 12
                                        text: String(modelData.name || "")
                                        onVisibleChanged: {
                                            if (visible) {
                                                text = String(modelData.name || "")
                                                forceActiveFocus()
                                                selectAll()
                                            }
                                        }
                                        onAccepted: {
                                            backend.scene.renameScene(index, text)
                                            scenesList.editingIndex = -1
                                        }
                                        Keys.onEscapePressed: scenesList.editingIndex = -1
                                    }

                                    CompactButton {
                                        visible: isActive && !isEditing
                                        text: qsTr("Ren")
                                        onClicked: scenesList.editingIndex = index
                                    }

                                    CompactButton {
                                        visible: isActive && !isEditing && backend.scene.sceneCount > 1
                                        text: qsTr("Del")
                                        onClicked: backend.scene.removeScene(index)
                                    }
                                }
                            }
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 1
                            color: theme.colors.selection
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Label {
                                text: qsTr("Sources")
                                font.bold: true
                                font.pixelSize: 13
                                Layout.fillWidth: true
                            }

                            Button {
                                objectName: "addSourceButton"
                                text: qsTr("+ Add")
                                focusPolicy: Qt.NoFocus
                                Material.roundedScale: theme.radius
                                onClicked: addDialog.open()
                            }
                        }

                        ListView {
                            id: sourcesList
                            objectName: "sourcesList"
                            Layout.fillWidth: true
                            Layout.preferredHeight: 170
                            clip: true
                            spacing: 3
                            model: backend.scene
                            currentIndex: backend.scene.selectedIndex

                            delegate: Rectangle {
                                required property int index
                                required property string sourceId
                                required property int sourceType
                                required property string name
                                required property bool sourceVisible
                                required property bool locked
                                required property bool muted
                                required property int filterCount
                                required property bool hasVisual
                                required property bool hasAudio
                                required property string deviceId

                                width: sourcesList.width
                                height: 38
                                radius: Math.min(4, theme.radius)
                                color: index === backend.scene.selectedIndex ? theme.colors.selection : "transparent"

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 8
                                    anchors.rightMargin: 6
                                    spacing: 6

                                    Rectangle {
                                        Layout.preferredWidth: 34
                                        Layout.preferredHeight: 20
                                        radius: Math.min(3, theme.radius)
                                        color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.18)

                                        Label {
                                            anchors.centerIn: parent
                                            text: win.typeTag(sourceType)
                                            font.pixelSize: 9
                                            font.bold: true
                                            color: theme.accent
                                        }
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 0
                                        opacity: sourceVisible ? 1.0 : 0.45

                                        Label {
                                            Layout.fillWidth: true
                                            text: name
                                            font.pixelSize: 12
                                            elide: Text.ElideRight
                                        }

                                        Label {
                                            Layout.fillWidth: true
                                            visible: sourceType === 0
                                            text: win.screenTargetText(deviceId)
                                            font.pixelSize: 10
                                            color: theme.colors.muted
                                            elide: Text.ElideRight
                                        }
                                    }

                                    CompactButton {
                                        visible: hasAudio && filterCount > 0
                                        text: String(filterCount)
                                        Layout.preferredWidth: 26
                                        Layout.preferredHeight: 24
                                        onClicked: {
                                            backend.scene.selectAudioSource(sourceId)
                                            win.filtersOpen = !win.filtersOpen
                                        }
                                    }

                                    CompactButton {
                                        visible: hasAudio
                                        text: muted ? qsTr("M") : qsTr("A")
                                        Layout.preferredWidth: 26
                                        Layout.preferredHeight: 24
                                        opacity: muted ? 0.5 : 1.0
                                        onClicked: backend.scene.toggleMuted(index)
                                    }

                                    CompactButton {
                                        visible: hasVisual
                                        text: locked ? qsTr("L") : qsTr("U")
                                        Layout.preferredWidth: 26
                                        Layout.preferredHeight: 24
                                        opacity: locked ? 1.0 : 0.55
                                        onClicked: backend.scene.toggleLocked(index)
                                    }

                                    CompactButton {
                                        text: sourceVisible ? qsTr("On") : qsTr("Off")
                                        Layout.preferredWidth: 32
                                        Layout.preferredHeight: 24
                                        opacity: sourceVisible ? 1.0 : 0.45
                                        onClicked: backend.scene.toggleVisible(index)
                                    }
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    anchors.rightMargin: 96
                                    onClicked: backend.scene.selectedIndex = index
                                }
                            }
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 1
                            color: theme.colors.selection
                        }

                        // Source Inspector
                        Flickable {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            contentHeight: inspectorCol.implicitHeight
                            clip: true

                            ColumnLayout {
                                id: inspectorCol
                                width: parent.width
                                spacing: 8
                                visible: win.selValid

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 4

                                    Label {
                                        Layout.fillWidth: true
                                        text: win.selValid ? String(win.sel.typeLabel) : ""
                                        font.bold: true
                                        font.pixelSize: 12
                                        color: theme.accent
                                        elide: Text.ElideRight
                                    }

                                    CompactButton {
                                        text: qsTr("Up")
                                        enabled: win.selIndex > 0
                                        Layout.preferredHeight: 26
                                        onClicked: backend.scene.moveSourceUp(win.selIndex)
                                    }

                                    CompactButton {
                                        text: qsTr("Dn")
                                        enabled: win.selIndex >= 0 && win.selIndex < backend.scene.count - 1
                                        Layout.preferredHeight: 26
                                        onClicked: backend.scene.moveSourceDown(win.selIndex)
                                    }

                                    CompactButton {
                                        text: qsTr("Del")
                                        enabled: backend.scene.count > 1
                                        Layout.preferredHeight: 26
                                        onClicked: backend.scene.removeSource(win.selIndex)
                                    }
                                }

                                // Device picker for Screen, Window, Camera, Mic, Desktop Audio
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    visible: win.selType >= 0 && win.selType <= 4

                                    Label {
                                        text: win.selType === 0 ? qsTr("Monitor") : qsTr("Device / Target")
                                        font.pixelSize: 11
                                        color: theme.colors.muted
                                    }

                                    ComboBox {
                                        Layout.fillWidth: true
                                        Material.roundedScale: theme.radius
                                        focusPolicy: Qt.NoFocus
                                        readonly property var devModel: win.inspectorDeviceModel(win.selType)
                                        model: devModel
                                        textRole: "name"
                                        valueRole: "id"
                                        currentIndex: win.findComboIndex(devModel, win.selValid ? String(win.sel.deviceId) : "")
                                        onActivated: backend.scene.setSourceProperty(win.selIndex, "deviceId", String(currentValue))
                                    }
                                }

                                // Workspace switcher for Screen Capture
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    visible: win.selType === 0

                                    Label {
                                        text: qsTr("Workspace")
                                        font.pixelSize: 11
                                        color: theme.colors.muted
                                    }

                                    ComboBox {
                                        Layout.fillWidth: true
                                        Material.roundedScale: theme.radius
                                        focusPolicy: Qt.NoFocus
                                        readonly property var wsModel: win.inspectorWorkspaceModel(
                                            win.selValid ? String(win.sel.deviceId) : "",
                                            win.selValid ? Number(win.sel.workspace || 0) : 0
                                        )
                                        model: wsModel
                                        textRole: "name"
                                        valueRole: "id"
                                        currentIndex: win.findComboIndex(wsModel, win.selValid ? Number(win.sel.workspace || 0) : 0)
                                        onActivated: {
                                            backend.scene.setSourceProperty(win.selIndex, "workspace", Number(currentValue))
                                            backend.applySourceWorkspace(win.selIndex)
                                        }
                                    }
                                }

                                // Screen region picker
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    visible: win.selType === 0

                                    Button {
                                        Layout.fillWidth: true
                                        text: qsTr("Pick Region")
                                        focusPolicy: Qt.NoFocus
                                        Material.roundedScale: theme.radius
                                        onClicked: backend.pickRegionForSource(win.selIndex)
                                    }

                                    Button {
                                        text: qsTr("Full")
                                        enabled: Boolean(win.selValid && win.sel.hasRegion)
                                        focusPolicy: Qt.NoFocus
                                        Material.roundedScale: theme.radius
                                        onClicked: backend.scene.clearRegionRect(win.selIndex)
                                    }
                                }

                                Label {
                                    Layout.fillWidth: true
                                    visible: win.selType === 0 && Boolean(win.selValid && win.sel.hasRegion)
                                    text: qsTr("Region: %1").arg(win.selValid ? String(win.sel.regionText) : "")
                                    font.pixelSize: 11
                                    color: theme.colors.muted
                                }

                                // Audio preset + filters shortcut for audio sources
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    visible: win.selType === 3 || win.selType === 4

                                    Label {
                                        text: qsTr("Audio Preset")
                                        font.pixelSize: 11
                                        color: theme.colors.muted
                                    }

                                    ComboBox {
                                        id: inspectorPresetCombo
                                        objectName: "inspectorPresetCombo"
                                        Layout.fillWidth: true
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
                                            const pid = win.selValid ? String(win.sel.filterPreset || "") : ""
                                            for (let i = 0; i < model.length; ++i) {
                                                if (model[i].id === pid)
                                                    return i
                                            }
                                            return -1
                                        }
                                        displayText: currentIndex >= 0 ? currentText : qsTr("Custom")
                                        onActivated: {
                                            if (win.selValid)
                                                backend.scene.applyAudioFilterPreset(String(win.sel.id), String(currentValue))
                                        }
                                    }

                                    Button {
                                        Layout.fillWidth: true
                                        text: {
                                            void translator.language
                                            const count = win.selValid ? Number(win.sel.filterCount) : 0
                                            return qsTr("Audio Filters (%1 active)").arg(count)
                                        }
                                        focusPolicy: Qt.NoFocus
                                        Material.roundedScale: theme.radius
                                        onClicked: {
                                            if (win.selValid)
                                                backend.scene.selectAudioSource(String(win.sel.id))
                                            win.filtersOpen = !win.filtersOpen
                                        }
                                    }
                                }

                                // Quick corner snap + video mask for visual layers (except text overlays)
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    visible: Boolean(win.selValid && win.sel.hasVisual && win.selType !== 7)

                                    Label {
                                        text: qsTr("PiP Position")
                                        font.pixelSize: 11
                                        color: theme.colors.muted
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 4
                                        CompactButton { Layout.fillWidth: true; text: qsTr("TL"); onClicked: backend.scene.placeCornerPip(win.selIndex, "top-left") }
                                        CompactButton { Layout.fillWidth: true; text: qsTr("TR"); onClicked: backend.scene.placeCornerPip(win.selIndex, "top-right") }
                                        CompactButton { Layout.fillWidth: true; text: qsTr("BL"); onClicked: backend.scene.placeCornerPip(win.selIndex, "bottom-left") }
                                        CompactButton { Layout.fillWidth: true; text: qsTr("BR"); onClicked: backend.scene.placeCornerPip(win.selIndex, "bottom-right") }
                                    }

                                    Label {
                                        text: qsTr("Video Mask")
                                        font.pixelSize: 11
                                        color: theme.colors.muted
                                    }

                                    ComboBox {
                                        id: maskCombo
                                        objectName: "maskCombo"
                                        Layout.fillWidth: true
                                        focusPolicy: Qt.NoFocus
                                        Material.roundedScale: theme.radius
                                        model: [
                                            { label: qsTr("Squircle (Broadcast)"), id: "squircle" },
                                            { label: qsTr("Chamfer (Bevel)"), id: "bevel" },
                                            { label: qsTr("Rounded"), id: "rounded" },
                                            { label: qsTr("Circle"), id: "circle" },
                                            { label: qsTr("Hexagon"), id: "hexagon" },
                                            { label: qsTr("None"), id: "none" }
                                        ]
                                        textRole: "label"
                                        valueRole: "id"
                                        currentIndex: win.findComboIndex(model, win.selValid ? String(win.sel.maskShape || "none") : "none")
                                        onActivated: backend.scene.setSourceProperty(win.selIndex, "maskShape", String(currentValue))
                                    }
                                }

                                // Camera crop controls
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    visible: win.selType === 2

                                    Label {
                                        text: qsTr("Crop Margins (px)")
                                        font.pixelSize: 11
                                        color: theme.colors.muted
                                    }

                                    GridLayout {
                                        Layout.fillWidth: true
                                        columns: 2
                                        rowSpacing: 4
                                        columnSpacing: 6

                                        Label { text: qsTr("Left: %1").arg(win.selValid ? Number(win.sel.cropLeft) : 0); font.pixelSize: 11 }
                                        Slider {
                                            id: cropLeftSlider
                                            Layout.fillWidth: true
                                            from: 0; to: 400; stepSize: 1
                                            focusPolicy: Qt.NoFocus
                                            onMoved: backend.scene.setSourceProperty(win.selIndex, "cropLeft", Math.round(value))
                                            Binding { target: cropLeftSlider; property: "value"; value: win.selValid ? Number(win.sel.cropLeft) : 0; when: !cropLeftSlider.pressed }
                                        }

                                        Label { text: qsTr("Top: %1").arg(win.selValid ? Number(win.sel.cropTop) : 0); font.pixelSize: 11 }
                                        Slider {
                                            id: cropTopSlider
                                            Layout.fillWidth: true
                                            from: 0; to: 300; stepSize: 1
                                            focusPolicy: Qt.NoFocus
                                            onMoved: backend.scene.setSourceProperty(win.selIndex, "cropTop", Math.round(value))
                                            Binding { target: cropTopSlider; property: "value"; value: win.selValid ? Number(win.sel.cropTop) : 0; when: !cropTopSlider.pressed }
                                        }

                                        Label { text: qsTr("Right: %1").arg(win.selValid ? Number(win.sel.cropRight) : 0); font.pixelSize: 11 }
                                        Slider {
                                            id: cropRightSlider
                                            Layout.fillWidth: true
                                            from: 0; to: 400; stepSize: 1
                                            focusPolicy: Qt.NoFocus
                                            onMoved: backend.scene.setSourceProperty(win.selIndex, "cropRight", Math.round(value))
                                            Binding { target: cropRightSlider; property: "value"; value: win.selValid ? Number(win.sel.cropRight) : 0; when: !cropRightSlider.pressed }
                                        }

                                        Label { text: qsTr("Bottom: %1").arg(win.selValid ? Number(win.sel.cropBottom) : 0); font.pixelSize: 11 }
                                        Slider {
                                            id: cropBottomSlider
                                            Layout.fillWidth: true
                                            from: 0; to: 300; stepSize: 1
                                            focusPolicy: Qt.NoFocus
                                            onMoved: backend.scene.setSourceProperty(win.selIndex, "cropBottom", Math.round(value))
                                            Binding { target: cropBottomSlider; property: "value"; value: win.selValid ? Number(win.sel.cropBottom) : 0; when: !cropBottomSlider.pressed }
                                        }
                                    }
                                }

                                // Image / Media file controls
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    visible: win.selType === 5 || win.selType === 6

                                    Button {
                                        Layout.fillWidth: true
                                        text: win.selType === 5 ? qsTr("Choose Image...") : qsTr("Choose Media...")
                                        focusPolicy: Qt.NoFocus
                                        Material.roundedScale: theme.radius
                                        onClicked: {
                                            if (win.selType === 5)
                                                backend.pickImageForSource(win.selIndex)
                                            else
                                                backend.pickMediaForSource(win.selIndex)
                                        }
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        visible: win.selType === 6
                                        spacing: 6

                                        Button {
                                            Layout.fillWidth: true
                                            text: (win.selValid && win.sel.mediaPlaying) ? qsTr("Pause Clip") : qsTr("Play Clip")
                                            focusPolicy: Qt.NoFocus
                                            Material.roundedScale: theme.radius
                                            onClicked: backend.scene.setSourceProperty(win.selIndex, "mediaPlaying", !(win.selValid && win.sel.mediaPlaying))
                                        }

                                        Button {
                                            text: qsTr("Restart")
                                            focusPolicy: Qt.NoFocus
                                            Material.roundedScale: theme.radius
                                            onClicked: if (win.selValid) backend.restartMedia(String(win.sel.id))
                                        }
                                    }

                                    CheckBox {
                                        visible: win.selType === 6
                                        text: qsTr("Loop Clip")
                                        checked: Boolean(win.selValid && win.sel.loopMedia)
                                        focusPolicy: Qt.NoFocus
                                        Material.roundedScale: theme.radius
                                        onToggled: backend.scene.setSourceProperty(win.selIndex, "loopMedia", checked)
                                    }
                                }

                                // Text / Lower-Third controls
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    visible: win.selType === 7

                                    TextField {
                                        id: overlayTitleField
                                        Layout.fillWidth: true
                                        Material.roundedScale: theme.radius
                                        placeholderText: qsTr("Headline text")
                                        text: win.selValid ? String(win.sel.text || "") : ""
                                        onTextEdited: backend.scene.setSourceProperty(win.selIndex, "text", text)
                                    }

                                    TextField {
                                        id: overlaySubtitleField
                                        Layout.fillWidth: true
                                        Material.roundedScale: theme.radius
                                        placeholderText: qsTr("Subtitle text")
                                        text: win.selValid ? String(win.sel.subtitle || "") : ""
                                        onTextEdited: backend.scene.setSourceProperty(win.selIndex, "subtitle", text)
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 6
                                        Label { text: qsTr("Text Size"); font.pixelSize: 11 }
                                        Slider {
                                            id: textSizeSlider
                                            Layout.fillWidth: true
                                            from: 18; to: 96; stepSize: 1
                                            focusPolicy: Qt.NoFocus
                                            onMoved: backend.scene.setSourceProperty(win.selIndex, "fontSize", Math.round(value))
                                            Binding { target: textSizeSlider; property: "value"; value: win.selValid ? Number(win.sel.fontSize || 36) : 36; when: !textSizeSlider.pressed }
                                        }
                                    }
                                }

                                // Visual opacity + Fit Canvas button
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    visible: Boolean(win.selValid && win.sel.hasVisual)

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 6
                                        Label { text: qsTr("Opacity"); font.pixelSize: 11; color: theme.colors.muted }
                                        Slider {
                                            id: opacitySlider
                                            Layout.fillWidth: true
                                            from: 0.1; to: 1.0; stepSize: 0.05
                                            focusPolicy: Qt.NoFocus
                                            onMoved: backend.scene.setSourceProperty(win.selIndex, "opacity", value)
                                            Binding { target: opacitySlider; property: "value"; value: win.selValid ? Number(win.sel.opacity || 1.0) : 1.0; when: !opacitySlider.pressed }
                                        }
                                        Button {
                                            text: qsTr("Fit")
                                            enabled: !Boolean(win.selValid && win.sel.locked)
                                            focusPolicy: Qt.NoFocus
                                            Material.roundedScale: theme.radius
                                            onClicked: backend.scene.fitSourceToCanvas(win.selIndex)
                                        }
                                    }
                                }
                            }
                        }

                        Button {
                            Layout.fillWidth: true
                            text: qsTr("Reset Default Studio")
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: theme.radius
                            onClicked: backend.scene.resetToDefaults()
                        }
                    }
                }

                // Draggable vertical splitter between Left Sidebar and Right Studio
                Item {
                    id: sidebarSplitter
                    objectName: "sidebarSplitter"
                    Layout.preferredWidth: 7
                    Layout.fillHeight: true

                    Rectangle {
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        width: (sidebarDrag.containsMouse || sidebarDrag.pressed) ? 2 : 1
                        color: (sidebarDrag.containsMouse || sidebarDrag.pressed) ? theme.accent : theme.colors.selection
                    }

                    MouseArea {
                        id: sidebarDrag
                        anchors.fill: parent
                        hoverEnabled: true
                        preventStealing: true
                        cursorShape: Qt.SplitHCursor
                        property real startX: 0
                        property real startWidth: 310
                        onPressed: function(mouse) {
                            startX = mapToItem(mainStudioRow, mouse.x, mouse.y).x
                            startWidth = win.sidebarWidth
                        }
                        onPositionChanged: function(mouse) {
                            if (!pressed)
                                return
                            const curX = mapToItem(mainStudioRow, mouse.x, mouse.y).x
                            const delta = win.rightToLeft ? (startX - curX) : (curX - startX)
                            const maxW = Math.max(240, mainStudioRow.width - 420)
                            win.sidebarWidth = Math.max(240, Math.min(maxW, startWidth + delta))
                        }
                        onDoubleClicked: win.sidebarWidth = 310
                    }
                }

                // Right Studio: Preview Canvas (top row) + Draggable Splitter + Audio Mixer / Filters Drawer (bottom row)
                ColumnLayout {
                    id: rightStudioCol
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 0

                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.minimumHeight: 160

                        CanvasStage {
                            anchors.fill: parent
                            anchors.topMargin: 8
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                        }
                    }

                    // Draggable horizontal splitter between top (Canvas) and bottom (Mixer / Filters) rows
                    Item {
                        id: rowSplitter
                        objectName: "rowSplitter"
                        Layout.fillWidth: true
                        Layout.preferredHeight: 10

                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                            height: (rowDrag.containsMouse || rowDrag.pressed) ? 2 : 1
                            color: (rowDrag.containsMouse || rowDrag.pressed) ? theme.accent : theme.colors.selection
                            opacity: (rowDrag.containsMouse || rowDrag.pressed) ? 1.0 : 0.7
                        }

                        Rectangle {
                            anchors.centerIn: parent
                            width: 36
                            height: 3
                            radius: 1.5
                            color: (rowDrag.containsMouse || rowDrag.pressed) ? theme.accent : theme.colors.muted
                            opacity: (rowDrag.containsMouse || rowDrag.pressed) ? 1.0 : 0.45
                        }

                        MouseArea {
                            id: rowDrag
                            anchors.fill: parent
                            hoverEnabled: true
                            preventStealing: true
                            cursorShape: Qt.SplitVCursor
                            property real startY: 0
                            property real startHeight: 148
                            onPressed: function(mouse) {
                                startY = mapToItem(rightStudioCol, mouse.x, mouse.y).y
                                startHeight = win.filtersOpen ? win.filtersHeight : win.mixerHeight
                            }
                            onPositionChanged: function(mouse) {
                                if (!pressed)
                                    return
                                const curY = mapToItem(rightStudioCol, mouse.x, mouse.y).y
                                const delta = startY - curY
                                const minH = win.filtersOpen ? 220 : 110
                                const maxH = Math.max(minH, rightStudioCol.height - 160)
                                const nextH = Math.max(minH, Math.min(maxH, startHeight + delta))
                                if (win.filtersOpen)
                                    win.filtersHeight = nextH
                                else
                                    win.mixerHeight = nextH
                            }
                            onDoubleClicked: {
                                if (win.filtersOpen)
                                    win.filtersHeight = 388
                                else
                                    win.mixerHeight = 148
                            }
                        }
                    }

                    Item {
                        Layout.fillWidth: true
                        Layout.preferredHeight: win.filtersOpen ? win.filtersHeight : win.mixerHeight
                        Layout.minimumHeight: win.filtersOpen ? 220 : 110

                        StackLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                            anchors.bottomMargin: 8
                            currentIndex: win.filtersOpen ? 1 : 0

                            // Mode 0: Audio Mixer
                            Rectangle {
                                color: theme.colors.lighter_background || theme.background
                                border.color: theme.colors.selection
                                border.width: 1
                                radius: Math.min(4, theme.radius)

                                ColumnLayout {
                                    anchors.fill: parent
                                    anchors.margins: 10
                                    spacing: 6

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 8

                                        Label {
                                            text: qsTr("Audio Mixer")
                                            font.bold: true
                                            font.pixelSize: 13
                                            Layout.fillWidth: true
                                        }

                                        CompactButton {
                                            objectName: "presetBadge"
                                            text: win.presetLabel(backend.scene.selectedFilters ? String(backend.scene.selectedFilters.preset || "") : "")
                                            onClicked: win.filtersOpen = true
                                        }

                                        CompactButton {
                                            objectName: "loudnessBadge"
                                            text: {
                                                void translator.language
                                                return backend.scene.targetLufs < 0
                                                    ? qsTr("%1 LUFS").arg(backend.scene.targetLufs)
                                                    : qsTr("LUFS Off")
                                            }
                                            onClicked: settingsDialog.open()
                                        }

                                        Button {
                                            objectName: "filtersButton"
                                            text: qsTr("Filters (F)")
                                            focusPolicy: Qt.NoFocus
                                            Material.roundedScale: theme.radius
                                            onClicked: win.filtersOpen = true
                                        }
                                    }

                                    ListView {
                                        id: mixerList
                                        objectName: "mixerList"
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        clip: true
                                        spacing: 6
                                        model: backend.audioSources

                                        delegate: RowLayout {
                                            required property string sourceId
                                            required property string name
                                            required property bool muted
                                            required property double volume
                                            required property double levelDb
                                            required property double peakDb
                                            required property int filterCount

                                            width: mixerList.width
                                            height: 36
                                            spacing: 10

                                            Label {
                                                Layout.preferredWidth: 145
                                                text: name
                                                font.pixelSize: 12
                                                font.bold: sourceId === backend.scene.selectedAudioSourceId
                                                elide: Text.ElideRight

                                                MouseArea {
                                                    anchors.fill: parent
                                                    onClicked: backend.scene.selectAudioSource(sourceId)
                                                }
                                            }

                                            CompactButton {
                                                objectName: "muteButton"
                                                text: muted ? qsTr("Muted") : qsTr("Live")
                                                Layout.preferredWidth: 62
                                                Layout.preferredHeight: 28
                                                opacity: muted ? 0.55 : 1.0
                                                onClicked: {
                                                    for (let i = 0; i < backend.scene.count; ++i) {
                                                        if (backend.scene.data(backend.scene.index(i, 0), Qt.UserRole + 1) === sourceId) {
                                                            backend.scene.toggleMuted(i)
                                                            break
                                                        }
                                                    }
                                                }
                                            }

                                            Slider {
                                                id: mixerVolSlider
                                                Layout.preferredWidth: 120
                                                from: 0.0; to: 1.5; stepSize: 0.05
                                                focusPolicy: Qt.NoFocus
                                                onMoved: {
                                                    for (let i = 0; i < backend.scene.count; ++i) {
                                                        if (backend.scene.data(backend.scene.index(i, 0), Qt.UserRole + 1) === sourceId) {
                                                            backend.scene.setVolume(i, value)
                                                            break
                                                        }
                                                    }
                                                }
                                                Binding { target: mixerVolSlider; property: "value"; value: volume; when: !mixerVolSlider.pressed }
                                            }

                                            Label {
                                                Layout.preferredWidth: 42
                                                text: win.fmtPct(volume)
                                                font.pixelSize: 11
                                                color: theme.colors.muted
                                            }

                                            // Real-time Peak/RMS segmented meter
                                            Rectangle {
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: 16
                                                radius: Math.min(3, theme.radius)
                                                color: theme.colors.selection

                                                Rectangle {
                                                    anchors.left: parent.left
                                                    anchors.top: parent.top
                                                    anchors.bottom: parent.bottom
                                                    anchors.margins: 2
                                                    width: Math.max(2, (parent.width - 4) * Math.max(0.0, Math.min(1.0, (levelDb + 60.0) / 60.0)))
                                                    radius: Math.min(2, theme.radius)
                                                    color: peakDb > -6.0 ? theme.colors.red
                                                         : (levelDb > -18.0 ? theme.colors.yellow : theme.colors.green)
                                                }

                                                Rectangle {
                                                    y: 2
                                                    height: parent.height - 4
                                                    width: 2
                                                    x: Math.max(2, Math.min(parent.width - 4, (parent.width - 4) * Math.max(0.0, Math.min(1.0, (peakDb + 60.0) / 60.0))))
                                                    color: theme.foreground
                                                    opacity: peakDb > -58.0 ? 0.9 : 0.0
                                                }
                                            }

                                            Label {
                                                Layout.preferredWidth: 68
                                                horizontalAlignment: Text.AlignRight
                                                text: win.fmtDb(levelDb)
                                                font.pixelSize: 11
                                                font.family: "monospace"
                                                color: theme.colors.muted
                                            }

                                            CompactButton {
                                                text: qsTr("%Ln filters", "", filterCount)
                                                Layout.preferredWidth: 78
                                                Layout.preferredHeight: 28
                                                onClicked: {
                                                    backend.scene.selectAudioSource(sourceId)
                                                    win.filtersOpen = true
                                                }
                                            }
                                        }
                                    }
                                }
                            }

                            // Mode 1: 5-Stage Audio Filters Drawer
                            FiltersDrawer {
                                objectName: "filtersDrawer"
                                rightToLeft: win.rightToLeft
                                onCloseRequested: win.filtersOpen = false
                            }
                        }
                    }
                }
            }
        }
    }

    AddSourceDialog {
        id: addDialog
        rightToLeft: win.rightToLeft
    }

    SettingsDialog {
        id: settingsDialog
        rightToLeft: win.rightToLeft
    }

    Dialog {
        id: quitDialog
        objectName: "quitDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        title: backend.streaming ? qsTr("Live Stream in Progress") : qsTr("Recording in Progress")
        Material.roundedScale: theme.radius

        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }

        contentItem: Item {
            implicitWidth: 380
            implicitHeight: quitCol.implicitHeight
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            ColumnLayout {
                id: quitCol
                width: parent.width
                spacing: 14

                Label {
                    Layout.fillWidth: true
                    text: backend.streaming
                        ? qsTr("End the live stream before quitting so your broadcast and backup close cleanly.")
                        : qsTr("Stop recording before quitting so your MP4 file is finalized safely.")
                    wrapMode: Text.Wrap
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Item { Layout.fillWidth: true }

                    Button {
                        text: backend.streaming ? qsTr("Keep Streaming") : qsTr("Keep Recording")
                        Material.roundedScale: theme.radius
                        onClicked: quitDialog.close()
                    }

                    Button {
                        id: stopAndQuitBtn
                        text: backend.streaming ? qsTr("End Stream") : qsTr("Stop & Save")
                        highlighted: true
                        Material.roundedScale: theme.radius
                        onClicked: {
                            quitDialog.close()
                            backend.stopRecording()
                        }
                        contentItem: Label {
                            text: stopAndQuitBtn.text
                            font: stopAndQuitBtn.font
                            color: theme.accentForeground
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }
            }
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24

        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Keyboard Shortcuts")
                font.bold: true
                font.pixelSize: 15
                Layout.bottomMargin: 4
            }

            Repeater {
                model: [
                    { keys: "Space", action: qsTr("Start, pause, or resume recording") },
                    { keys: "S", action: qsTr("Stop and save MP4 recording") },
                    { keys: "A", action: qsTr("Add source") },
                    { keys: "1–9", action: qsTr("Switch scene") },
                    { keys: "F", action: qsTr("Toggle audio filters") },
                    { keys: "M", action: qsTr("Mute or unmute audio source") },
                    { keys: "V", action: qsTr("Show or hide selected source") },
                    { keys: "L", action: qsTr("Lock or unlock selected visual layer") },
                    { keys: "Delete", action: qsTr("Remove selected source") },
                    { keys: qsTr("Drag handle"), action: qsTr("Resize, keeping the source's shape") },
                    { keys: qsTr("Shift + drag handle"), action: qsTr("Resize freely") },
                    { keys: qsTr("Alt + drag handle"), action: qsTr("Crop the source") },
                    { keys: qsTr("Ctrl + drag"), action: qsTr("Disable edge snapping") },
                    { keys: "Ctrl+,", action: qsTr("Open studio settings") },
                    { keys: "?", action: qsTr("Show or hide shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]

                delegate: RowLayout {
                    required property var modelData
                    spacing: 20

                    Label {
                        Layout.preferredWidth: 76
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }

                    Label {
                        text: modelData.action
                    }
                }
            }
        }
    }
}
