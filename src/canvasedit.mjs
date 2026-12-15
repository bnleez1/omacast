// Canvas drag math for moving, resizing and cropping a visual source.
//
// Modes: 0 move, 1 top-left, 2 top-right, 3 bottom-left, 4 bottom-right,
//        5 top, 6 bottom, 7 left, 8 right.
// Geometry is in canvas units (1920x1080); crop is in source pixels.
//
// - Resizing keeps the source's aspect ratio (its cropped frame, or the box's own shape
//   when no frame has arrived yet); `free` drops the lock.
// - Cropping (`crop`) moves the dragged edges and trims the same part of the picture,
//   so the content keeps its size and position, as Alt + drag does in OBS Studio.
// - Snapping (`snap`) magnetically aligns dragged/resized edges and corners to the canvas
//   sides, center, and other visible sources, as in OBS Studio (hold Ctrl to disable).

export const CANVAS_W = 1920
export const CANVAS_H = 1080
export const MIN_SIZE = 40
export const DEFAULT_SNAP_DIST = 20

const LEFT = [1, 3, 7]
const RIGHT = [2, 4, 8]
const TOP = [1, 2, 5]
const BOTTOM = [3, 4, 6]

function clamp(v, lo, hi) {
    return Math.max(lo, Math.min(hi, v))
}

function buildSnapTargets(others) {
    const xs = [0, CANVAS_W / 2, CANVAS_W]
    const ys = [0, CANVAS_H / 2, CANVAS_H]
    if (others) {
        for (let i = 0; i < others.length; ++i) {
            const o = others[i]
            xs.push(o.x, o.x + o.w)
            ys.push(o.y, o.y + o.h)
        }
    }
    return { xs: xs, ys: ys }
}

function bestEdgeSnap(value, targets, dist) {
    let best = null
    for (let i = 0; i < targets.length; ++i) {
        const delta = targets[i] - value
        const ad = Math.abs(delta)
        if (ad <= dist && (!best || ad < best.abs))
            best = { delta: delta, target: targets[i], abs: ad }
    }
    return best
}

function pickBestSnap(snaps) {
    let best = null
    for (let i = 0; i < snaps.length; ++i) {
        if (snaps[i] && (!best || snaps[i].abs < best.abs))
            best = snaps[i]
    }
    return best
}

function placeAspectBox(s, out, w, aspect, left, right, top, bottom) {
    const h = w / aspect
    out.w = w
    out.h = h
    // Anchor the opposite edge; an edge drag stays centred on the other axis.
    if (left) out.x = s.x + s.w - w
    else if (!right) out.x = s.x + (s.w - w) / 2
    if (top) out.y = s.y + s.h - h
    else if (!bottom) out.y = s.y + (s.h - h) / 2
}

// s: { x, y, w, h, cropLeft, cropTop, cropRight, cropBottom, frameW, frameH }
// opts: { crop, free, snap, snapDist, others }
// Returns { x, y, w, h, cropLeft, cropTop, cropRight, cropBottom, snapX, snapY }.
export function drag(s, mode, dx, dy, opts) {
    const o = opts || {}
    const out = {
        x: s.x, y: s.y, w: s.w, h: s.h,
        cropLeft: s.cropLeft || 0, cropTop: s.cropTop || 0,
        cropRight: s.cropRight || 0, cropBottom: s.cropBottom || 0,
        snapX: null, snapY: null,
    }
    const doSnap = Boolean(o.snap) && !o.crop
    const dist = o.snapDist > 0 ? o.snapDist : DEFAULT_SNAP_DIST

    if (mode === 0) {
        out.x = s.x + dx
        out.y = s.y + dy
        if (doSnap) {
            const targets = buildSnapTargets(o.others)
            const sx = pickBestSnap([
                bestEdgeSnap(out.x, targets.xs, dist),
                bestEdgeSnap(out.x + out.w, targets.xs, dist),
                bestEdgeSnap(out.x + out.w / 2, [CANVAS_W / 2], dist),
            ])
            if (sx) {
                out.x += sx.delta
                out.snapX = sx.target
            }
            const sy = pickBestSnap([
                bestEdgeSnap(out.y, targets.ys, dist),
                bestEdgeSnap(out.y + out.h, targets.ys, dist),
                bestEdgeSnap(out.y + out.h / 2, [CANVAS_H / 2], dist),
            ])
            if (sy) {
                out.y += sy.delta
                out.snapY = sy.target
            }
        }
        return out
    }

    const left = LEFT.includes(mode)
    const right = RIGHT.includes(mode)
    const top = TOP.includes(mode)
    const bottom = BOTTOM.includes(mode)

    if (o.crop)
        return cropDrag(s, out, left, right, top, bottom, dx, dy)

    if (o.free) {
        if (left) { out.w = Math.max(MIN_SIZE, s.w - dx); out.x = s.x + s.w - out.w }
        if (right) out.w = Math.max(MIN_SIZE, s.w + dx)
        if (top) { out.h = Math.max(MIN_SIZE, s.h - dy); out.y = s.y + s.h - out.h }
        if (bottom) out.h = Math.max(MIN_SIZE, s.h + dy)
        if (doSnap) {
            const targets = buildSnapTargets(o.others)
            if (left) {
                const bx = bestEdgeSnap(out.x, targets.xs, dist)
                if (bx && (s.x + s.w - bx.target) >= MIN_SIZE) {
                    out.x = bx.target
                    out.w = s.x + s.w - out.x
                    out.snapX = bx.target
                }
            } else if (right) {
                const bx = bestEdgeSnap(out.x + out.w, targets.xs, dist)
                if (bx && (bx.target - out.x) >= MIN_SIZE) {
                    out.w = bx.target - out.x
                    out.snapX = bx.target
                }
            }
            if (top) {
                const by = bestEdgeSnap(out.y, targets.ys, dist)
                if (by && (s.y + s.h - by.target) >= MIN_SIZE) {
                    out.y = by.target
                    out.h = s.y + s.h - out.y
                    out.snapY = by.target
                }
            } else if (bottom) {
                const by = bestEdgeSnap(out.y + out.h, targets.ys, dist)
                if (by && (by.target - out.y) >= MIN_SIZE) {
                    out.h = by.target - out.y
                    out.snapY = by.target
                }
            }
        }
        return out
    }

    const aspect = sourceAspect(s)
    const minW = Math.max(MIN_SIZE, MIN_SIZE * aspect)
    const wantW = left ? s.w - dx : right ? s.w + dx : 0
    const wantH = top ? s.h - dy : bottom ? s.h + dy : 0

    let w
    if ((left || right) && (top || bottom))
        w = Math.max(wantW, wantH * aspect) // corner: follow whichever edge went further
    else if (left || right)
        w = wantW
    else
        w = wantH * aspect
    w = Math.max(w, minW)
    placeAspectBox(s, out, w, aspect, left, right, top, bottom)

    if (doSnap) {
        const targets = buildSnapTargets(o.others)
        let candX = null
        let candY = null
        if (left || right) {
            const edgeX = left ? out.x : (out.x + out.w)
            const bx = bestEdgeSnap(edgeX, targets.xs, dist)
            if (bx) {
                const nw = left ? (s.x + s.w - bx.target) : (bx.target - s.x)
                if (nw >= minW)
                    candX = { w: nw, abs: bx.abs, target: bx.target }
            }
        }
        if (top || bottom) {
            const edgeY = top ? out.y : (out.y + out.h)
            const by = bestEdgeSnap(edgeY, targets.ys, dist)
            if (by) {
                const nh = top ? (s.y + s.h - by.target) : (by.target - s.y)
                const nw = nh * aspect
                if (nw >= minW)
                    candY = { w: nw, abs: by.abs, target: by.target }
            }
        }
        if (candX && (!candY || candX.abs <= candY.abs)) {
            placeAspectBox(s, out, candX.w, aspect, left, right, top, bottom)
        } else if (candY) {
            placeAspectBox(s, out, candY.w, aspect, left, right, top, bottom)
        }
        if (left || right) {
            const hitX = bestEdgeSnap(left ? out.x : (out.x + out.w), targets.xs, 0.01)
            if (hitX) out.snapX = hitX.target
        }
        if (top || bottom) {
            const hitY = bestEdgeSnap(top ? out.y : (out.y + out.h), targets.ys, 0.01)
            if (hitY) out.snapY = hitY.target
        }
    }
    return out
}

export function sourceAspect(s) {
    const fw = (s.frameW || 0) - (s.cropLeft || 0) - (s.cropRight || 0)
    const fh = (s.frameH || 0) - (s.cropTop || 0) - (s.cropBottom || 0)
    if (fw > 0 && fh > 0)
        return fw / fh
    return s.h > 0 ? s.w / s.h : 16 / 9
}

function cropDrag(s, out, left, right, top, bottom, dx, dy) {
    const fw = s.frameW || 0
    const fh = s.frameH || 0
    if (fw <= 0 || fh <= 0 || s.w <= 0 || s.h <= 0)
        return out // no frame yet: nothing to measure the crop against

    const cl = out.cropLeft, ct = out.cropTop, cr = out.cropRight, cb = out.cropBottom
    const kx = Math.max(1, fw - cl - cr) / s.w // source pixels per canvas unit
    const ky = Math.max(1, fh - ct - cb) / s.h

    if (left) {
        const nl = Math.round(clamp(cl + dx * kx, 0, fw - cr - MIN_SIZE * kx))
        const shift = (nl - cl) / kx
        out.cropLeft = nl
        out.x = s.x + shift
        out.w = s.w - shift
    }
    if (right) {
        const nr = Math.round(clamp(cr - dx * kx, 0, fw - out.cropLeft - MIN_SIZE * kx))
        out.cropRight = nr
        out.w = out.w - (nr - cr) / kx
    }
    if (top) {
        const nt = Math.round(clamp(ct + dy * ky, 0, fh - cb - MIN_SIZE * ky))
        const shift = (nt - ct) / ky
        out.cropTop = nt
        out.y = s.y + shift
        out.h = s.h - shift
    }
    if (bottom) {
        const nb = Math.round(clamp(cb - dy * ky, 0, fh - out.cropTop - MIN_SIZE * ky))
        out.cropBottom = nb
        out.h = out.h - (nb - cb) / ky
    }
    return out
}
