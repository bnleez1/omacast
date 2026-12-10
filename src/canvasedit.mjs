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

export const MIN_SIZE = 40

const LEFT = [1, 3, 7]
const RIGHT = [2, 4, 8]
const TOP = [1, 2, 5]
const BOTTOM = [3, 4, 6]

function clamp(v, lo, hi) {
    return Math.max(lo, Math.min(hi, v))
}

// s: { x, y, w, h, cropLeft, cropTop, cropRight, cropBottom, frameW, frameH }
// Returns { x, y, w, h, cropLeft, cropTop, cropRight, cropBottom }.
export function drag(s, mode, dx, dy, opts) {
    const o = opts || {}
    const out = {
        x: s.x, y: s.y, w: s.w, h: s.h,
        cropLeft: s.cropLeft || 0, cropTop: s.cropTop || 0,
        cropRight: s.cropRight || 0, cropBottom: s.cropBottom || 0,
    }

    if (mode === 0) {
        out.x = s.x + dx
        out.y = s.y + dy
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
        return out
    }

    const aspect = sourceAspect(s)
    const wantW = left ? s.w - dx : right ? s.w + dx : 0
    const wantH = top ? s.h - dy : bottom ? s.h + dy : 0

    let w
    if ((left || right) && (top || bottom))
        w = Math.max(wantW, wantH * aspect) // corner: follow whichever edge went further
    else if (left || right)
        w = wantW
    else
        w = wantH * aspect
    w = Math.max(w, MIN_SIZE, MIN_SIZE * aspect)
    const h = w / aspect

    out.w = w
    out.h = h
    // Anchor the opposite edge; an edge drag stays centred on the other axis.
    if (left) out.x = s.x + s.w - w
    else if (!right) out.x = s.x + (s.w - w) / 2
    if (top) out.y = s.y + s.h - h
    else if (!bottom) out.y = s.y + (s.h - h) / 2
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
