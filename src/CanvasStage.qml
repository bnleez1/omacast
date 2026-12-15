import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import "canvasedit.mjs" as Edit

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

    // Which handle (1..8), the body (0), or nothing (-1) is under a point on the stage.
    function hitMode(px, py) {
        const sx = originX + Number(sel.x) * scaleX
        const sy = originY + Number(sel.y) * scaleY
        const sw = Number(sel.width) * scaleX
        const sh = Number(sel.height) * scaleY
        const hit = 10
        const spots = [[0, 0], [1, 0], [0, 1], [1, 1], [0.5, 0], [0.5, 1], [0, 0.5], [1, 0.5]]
        for (let i = 0; i < spots.length; ++i) {
            if (Math.abs(px - (sx + spots[i][0] * sw)) <= hit && Math.abs(py - (sy + spots[i][1] * sh)) <= hit)
                return i + 1
        }
        if (px >= sx && px <= sx + sw && py >= sy && py <= sy + sh)
            return 0
        return -1
    }

    function cursorForMode(mode) {
        if (mode === 1 || mode === 4) return Qt.SizeFDiagCursor
        if (mode === 2 || mode === 3) return Qt.SizeBDiagCursor
        if (mode === 5 || mode === 6) return Qt.SizeVerCursor
        if (mode === 7 || mode === 8) return Qt.SizeHorCursor
        if (mode === 0) return Qt.SizeAllCursor
        return Qt.ArrowCursor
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

            // Handles in drag-mode order 1..8: four corners, then top, bottom, left, right edges.
            Repeater {
                model: stage.selLocked ? 0 : 8
                delegate: Rectangle {
                    required property int index
                    readonly property var spot: [[0, 0], [1, 0], [0, 1], [1, 1], [0.5, 0], [0.5, 1], [0, 0.5], [1, 0.5]][index]
                    width: index < 4 ? 10 : 8
                    height: index < 4 ? 10 : 8
                    radius: Math.min(2, theme.radius)
                    color: theme.accent
                    border.color: theme.background
                    border.width: 1
                    x: spot[0] * parent.width - width / 2
                    y: spot[1] * parent.height - height / 2
                }
            }
        }

        // Snap guide lines shown while dragging/resizing snaps to canvas edges, center, or other sources.
        Rectangle {
            id: snapGuideX
            visible: stageDrag.dragging && stageDrag.snapX !== null && stageImage.paintedWidth > 0
            x: Math.max(stage.originX, Math.min(stage.originX + stageImage.paintedWidth - 1,
                        stage.originX + Number(stageDrag.snapX || 0) * stage.scaleX))
            y: stage.originY
            width: 1
            height: stageImage.paintedHeight
            color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.85)
        }

        Rectangle {
            id: snapGuideY
            visible: stageDrag.dragging && stageDrag.snapY !== null && stageImage.paintedHeight > 0
            x: stage.originX
            y: Math.max(stage.originY, Math.min(stage.originY + stageImage.paintedHeight - 1,
                        stage.originY + Number(stageDrag.snapY || 0) * stage.scaleY))
            width: stageImage.paintedWidth
            height: 1
            color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.85)
        }

        // Drag a source to move it. Corner and edge handles resize it and keep its aspect
        // ratio (hold Shift to resize freely). Hold Alt on a handle to crop instead, and
        // hold Ctrl to disable edge/corner snapping, as in OBS Studio.
        MouseArea {
            id: stageDrag
            anchors.fill: parent
            hoverEnabled: true
            preventStealing: true
            cursorShape: stage.cursorForMode(dragging ? dragMode : hoverMode)

            property bool dragging: false
            property int dragMode: 0 // see canvasedit.mjs
            property int hoverMode: -1
            property real startMouseX: 0
            property real startMouseY: 0
            property var start: null
            property var snapOthers: []
            property var snapX: null
            property var snapY: null

            function beginDrag(mouse, mode, src) {
                const frame = backend.sourceFrameSize(String(src.id))
                dragging = true
                dragMode = mode
                startMouseX = mouse.x
                startMouseY = mouse.y
                snapX = null
                snapY = null
                snapOthers = backend.scene.otherVisualRects(backend.scene.selectedIndex)
                start = {
                    x: Number(src.x), y: Number(src.y), w: Number(src.width), h: Number(src.height),
                    cropLeft: Number(src.cropLeft || 0), cropTop: Number(src.cropTop || 0),
                    cropRight: Number(src.cropRight || 0), cropBottom: Number(src.cropBottom || 0),
                    frameW: frame.width > 0 ? frame.width : 0, frameH: frame.height > 0 ? frame.height : 0,
                }
            }

            onPressed: function(mouse) {
                if (stage.selVisual && !stage.selLocked) {
                    const mode = stage.hitMode(mouse.x, mouse.y)
                    if (mode >= 0) {
                        beginDrag(mouse, mode, stage.sel)
                        return
                    }
                }

                dragging = false
                const cx = stage.toCanvasX(mouse.x)
                const cy = stage.toCanvasY(mouse.y)
                if (backend.scene.selectAtCanvasPoint(cx, cy)) {
                    const nextSel = backend.scene.selectedSource
                    if (nextSel && nextSel.hasVisual && !nextSel.locked)
                        beginDrag(mouse, 0, nextSel)
                }
            }

            onPositionChanged: function(mouse) {
                if (!dragging) {
                    hoverMode = (stage.selVisual && !stage.selLocked) ? stage.hitMode(mouse.x, mouse.y) : -1
                    return
                }
                if (stage.selLocked || !start)
                    return
                const dx = (mouse.x - startMouseX) / stage.scaleX
                const dy = (mouse.y - startMouseY) / stage.scaleY
                const crop = (mouse.modifiers & Qt.AltModifier) !== 0
                const free = (mouse.modifiers & Qt.ShiftModifier) !== 0
                const snap = (mouse.modifiers & Qt.ControlModifier) === 0
                const snapDist = stage.scaleX > 0 ? (10.0 / stage.scaleX) : Edit.DEFAULT_SNAP_DIST
                const r = Edit.drag(start, dragMode, dx, dy, {
                    crop: crop, free: free, snap: snap, snapDist: snapDist, others: snapOthers,
                })
                snapX = r.snapX
                snapY = r.snapY
                const index = backend.scene.selectedIndex
                if (crop && dragMode !== 0)
                    backend.scene.setSourceCropGeometry(index, r.x, r.y, r.w, r.h,
                                                        r.cropLeft, r.cropTop, r.cropRight, r.cropBottom)
                else
                    backend.scene.setSourceGeometry(index, r.x, r.y, r.w, r.h)
            }

            onReleased: {
                dragging = false
                snapX = null
                snapY = null
            }
            onCanceled: {
                dragging = false
                snapX = null
                snapY = null
            }
            onExited: hoverMode = -1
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
