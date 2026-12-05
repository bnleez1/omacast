import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

Rectangle {
    id: stage
    color: "#08090c"
    radius: Math.min(4, theme.radius)
    clip: true

    readonly property var sel: backend.scene.selectedSource
    readonly property bool selVisual: Boolean(sel && sel.hasVisual && sel.visible)
    readonly property bool selLocked: Boolean(sel && sel.locked)

    readonly property real originX: (stageImage.width - stageImage.paintedWidth) / 2.0
    readonly property real originY: (stageImage.height - stageImage.paintedHeight) / 2.0
    readonly property real scaleX: stageImage.paintedWidth > 0 ? (stageImage.paintedWidth / 1920.0) : 1.0
    readonly property real scaleY: stageImage.paintedHeight > 0 ? (stageImage.paintedHeight / 1080.0) : 1.0

    function toCanvasX(px) {
        return Math.max(0.0, Math.min(1920.0, (px - originX) / scaleX))
    }

    function toCanvasY(py) {
        return Math.max(0.0, Math.min(1080.0, (py - originY) / scaleY))
    }

    // Keep video canvas coordinates strictly spatial (never RTL-mirrored).
    Item {
        id: spatialRoot
        anchors.fill: parent
        anchors.margins: 8
        LayoutMirroring.enabled: false
        LayoutMirroring.childrenInherit: true

        Image {
            id: stageImage
            anchors.fill: parent
            fillMode: Image.PreserveAspectFit
            cache: false
            asynchronous: false
            smooth: true
            source: "image://preview/" + backend.frameRevision
        }

        // Selection frame & 4 corner resize handles for the active visual source.
        Rectangle {
            id: selectionBox
            visible: stage.selVisual && stageImage.paintedWidth > 0
            x: stage.originX + Number(stage.sel.x || 0) * stage.scaleX
            y: stage.originY + Number(stage.sel.y || 0) * stage.scaleY
            width: Math.max(8, Number(stage.sel.width || 0) * stage.scaleX)
            height: Math.max(8, Number(stage.sel.height || 0) * stage.scaleY)
            color: "transparent"
            border.width: 2
            border.color: stage.selLocked ? theme.colors.muted : theme.accent
            radius: Math.min(2, theme.radius)

            Repeater {
                model: stage.selLocked ? 0 : 4
                delegate: Rectangle {
                    required property int index
                    width: 10
                    height: 10
                    radius: Math.min(2, theme.radius)
                    color: theme.accent
                    border.color: theme.background
                    border.width: 1
                    x: (index % 2 === 0) ? -5 : parent.width - 5
                    y: (index < 2) ? -5 : parent.height - 5
                }
            }
        }

        MouseArea {
            id: stageDrag
            anchors.fill: parent
            hoverEnabled: true
            preventStealing: true

            property bool dragging: false
            property int dragMode: 0 // 0=move, 1=TL, 2=TR, 3=BL, 4=BR
            property real startMouseX: 0
            property real startMouseY: 0
            property real origX: 0
            property real origY: 0
            property real origW: 0
            property real origH: 0

            onPressed: function(mouse) {
                if (stage.selVisual && !stage.selLocked) {
                    const sx = stage.originX + Number(stage.sel.x) * stage.scaleX
                    const sy = stage.originY + Number(stage.sel.y) * stage.scaleY
                    const sw = Number(stage.sel.width) * stage.scaleX
                    const sh = Number(stage.sel.height) * stage.scaleY
                    const hit = 14

                    let mode = -1
                    if (Math.abs(mouse.x - sx) <= hit && Math.abs(mouse.y - sy) <= hit)
                        mode = 1
                    else if (Math.abs(mouse.x - (sx + sw)) <= hit && Math.abs(mouse.y - sy) <= hit)
                        mode = 2
                    else if (Math.abs(mouse.x - sx) <= hit && Math.abs(mouse.y - (sy + sh)) <= hit)
                        mode = 3
                    else if (Math.abs(mouse.x - (sx + sw)) <= hit && Math.abs(mouse.y - (sy + sh)) <= hit)
                        mode = 4
                    else if (mouse.x >= sx && mouse.x <= sx + sw && mouse.y >= sy && mouse.y <= sy + sh)
                        mode = 0

                    if (mode >= 0) {
                        dragging = true
                        dragMode = mode
                        startMouseX = mouse.x
                        startMouseY = mouse.y
                        origX = Number(stage.sel.x)
                        origY = Number(stage.sel.y)
                        origW = Number(stage.sel.width)
                        origH = Number(stage.sel.height)
                        return
                    }
                }

                dragging = false
                const cx = stage.toCanvasX(mouse.x)
                const cy = stage.toCanvasY(mouse.y)
                if (backend.scene.selectAtCanvasPoint(cx, cy)) {
                    const nextSel = backend.scene.selectedSource
                    if (nextSel && nextSel.hasVisual && !nextSel.locked) {
                        dragging = true
                        dragMode = 0
                        startMouseX = mouse.x
                        startMouseY = mouse.y
                        origX = Number(nextSel.x)
                        origY = Number(nextSel.y)
                        origW = Number(nextSel.width)
                        origH = Number(nextSel.height)
                    }
                }
            }

            onPositionChanged: function(mouse) {
                if (!dragging || stage.selLocked)
                    return
                const dx = (mouse.x - startMouseX) / stage.scaleX
                const dy = (mouse.y - startMouseY) / stage.scaleY
                const minSize = 80.0

                let nx = origX
                let ny = origY
                let nw = origW
                let nh = origH

                if (dragMode === 0) {
                    nx = origX + dx
                    ny = origY + dy
                } else if (dragMode === 1) {
                    nw = Math.max(minSize, origW - dx)
                    nh = Math.max(minSize, origH - dy)
                    nx = origX + (origW - nw)
                    ny = origY + (origH - nh)
                } else if (dragMode === 2) {
                    nw = Math.max(minSize, origW + dx)
                    nh = Math.max(minSize, origH - dy)
                    ny = origY + (origH - nh)
                } else if (dragMode === 3) {
                    nw = Math.max(minSize, origW - dx)
                    nh = Math.max(minSize, origH + dy)
                    nx = origX + (origW - nw)
                } else if (dragMode === 4) {
                    nw = Math.max(minSize, origW + dx)
                    nh = Math.max(minSize, origH + dy)
                }

                backend.scene.setSourceGeometry(backend.scene.selectedIndex, nx, ny, nw, nh)
            }

            onReleased: dragging = false
        }

        DropArea {
            id: fileDrop
            anchors.fill: parent
            onDropped: function(drop) {
                if (drop.hasUrls && drop.urls.length > 0) {
                    const cx = stage.toCanvasX(drop.x)
                    const cy = stage.toCanvasY(drop.y)
                    backend.addDroppedFile(drop.urls[0].toString(), cx, cy)
                }
            }

            Rectangle {
                anchors.fill: parent
                visible: fileDrop.containsDrag
                color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.14)
                border.width: 2
                border.color: theme.accent
                radius: Math.min(4, theme.radius)

                Label {
                    anchors.centerIn: parent
                    text: qsTr("Drop image or media clip onto canvas")
                    color: "#ffffff"
                    font.bold: true
                    padding: 12
                    background: Rectangle {
                        color: "#cc101218"
                        radius: Math.min(4, theme.radius)
                    }
                }
            }
        }

        Rectangle {
            anchors.left: parent.left
            anchors.bottom: parent.bottom
            anchors.margins: 10
            visible: stage.selVisual && stage.selLocked
            color: "#b811131a"
            radius: Math.min(4, theme.radius)
            implicitWidth: lockBadgeLabel.implicitWidth + 16
            implicitHeight: lockBadgeLabel.implicitHeight + 8

            Label {
                id: lockBadgeLabel
                anchors.centerIn: parent
                text: qsTr("Layer locked")
                color: "#d0d4dc"
                font.pixelSize: 11
            }
        }
    }
}
