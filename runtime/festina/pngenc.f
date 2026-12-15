// runtime.md phase 7, slice 9a: PNG encoding, in Festina.
//
// What Cairo's writer (libpng over zlib) did for `save`, `saveCanvas`,
// an `img` stored in a database column and a clip's bytes. The pixels it
// is given are straight (not premultiplied) 8-bit samples, three or four
// to a pixel, row after row -- the C side unpremultiplies the surface the
// way Cairo does (cairo-png.c: (c * 255 + a / 2) / a) and says whether the
// picture has any transparency at all: a fully opaque one is written as
// RGB, as Cairo writes it, a third smaller before compression.
//
// The rest is libpng's default strategy, reduced to what matters: every
// row is tried under each of the five filters and keeps the one whose
// filtered bytes, read as signed, sum to the least (the "minimum sum of
// absolute differences" heuristic libpng itself uses), and the whole is
// one zlib stream in one IDAT chunk.

import deflate.f
import checksums.f

// ---- the filters (PNG 1.2 section 9) --------------------------------

int func pngeAbs(v:int) {
    if v < 0 { return 0 - v }
    return v
}

int func pngePaeth(a:int, b:int, c:int) {
    int p = (a + b) - c
    int pa = pngeAbs(p - a)
    int pb = pngeAbs(p - b)
    int pc = pngeAbs(p - c)
    if pa <= pb && pa <= pc { return a }
    if pb <= pc { return b }
    return c
}

// A filtered byte read as signed, absolute: the cost the heuristic sums.
int func pngCost(v:int) {
    if v > 127 { return 256 - v }
    return v
}

// The raw scanlines of the picture: each row preceded by the filter type
// that made it smallest.
arr[int] func pngFilterAll(pixels:arr[int], w:int, h:int, bpp:int) {
    int stride = w * bpp
    amor arr[int] out = []
    arr[int] cand = []
    int k = 0
    while k < stride {
        cand.push(0)
        k = k + 1
    }
    arr[int] best = []
    k = 0
    while k < stride {
        best.push(0)
        k = k + 1
    }
    int y = 0
    while y < h {
        int row = y * stride
        int up = row - stride
        int bestType = 0
        int bestCost = 0
        int type = 0
        while type < 5 {
            int cost = 0
            int i = 0
            while i < stride {
                int x = pixels[row + i]
                int a = 0
                int b = 0
                int c = 0
                if i >= bpp { a = pixels[row + i - bpp] }
                if y > 0 {
                    b = pixels[up + i]
                    if i >= bpp { c = pixels[up + i - bpp] }
                }
                int pred = 0
                if type == 1 { pred = a }
                if type == 2 { pred = b }
                if type == 3 { pred = (a + b) >> 1 }
                if type == 4 { pred = pngePaeth(a, b, c) }
                int f = (x - pred) & 255
                cand[i] = f
                cost = cost + pngCost(f)
                i = i + 1
            }
            if type == 0 || cost < bestCost {
                bestCost = cost
                bestType = type
                i = 0
                while i < stride {
                    best[i] = cand[i]
                    i = i + 1
                }
            }
            type = type + 1
        }
        out.push(bestType)
        int i2 = 0
        while i2 < stride {
            out.push(best[i2])
            i2 = i2 + 1
        }
        y = y + 1
    }
    return out.splice(0, out.length)
}

// ---- chunks (PNG 1.2 section 5) -----------------------------------

void func pngBe32(out:amor arr[int], v:int) {
    out.push((v >> 24) & 255)
    out.push((v >> 16) & 255)
    out.push((v >> 8) & 255)
    out.push(v & 255)
}

// One chunk: length, type, data, and the CRC-32 of type and data.
void func pngChunk(out:amor arr[int], t0:int, t1:int, t2:int, t3:int, data:arr[int]) {
    pngBe32(out, data.length)
    arr[int] body = [t0, t1, t2, t3]
    int i = 0
    while i < data.length {
        body.push(data[i])
        i = i + 1
    }
    i = 0
    while i < body.length {
        out.push(body[i])
        i = i + 1
    }
    pngBe32(out, crc32(body))
}

// A whole PNG file. `pixels` are w * h * channels samples, channels 3
// (RGB) or 4 (RGBA); anything else, or a size the samples do not fill,
// answers an empty array and the caller reports it.
arr[int] func pngEncode(pixels:arr[int], w:int, h:int, channels:int) {
    arr[int] none = []
    if channels != 3 && channels != 4 { return none }
    if w < 1 || h < 1 { return none }
    if pixels.length != w * h * channels { return none }
    arr[int] raw = pngFilterAll(pixels, w, h, channels)
    arr[int] z = zlibCompress(raw)

    amor arr[int] out = []
    arr[int] sig = [137, 80, 78, 71, 13, 10, 26, 10]
    int i = 0
    while i < sig.length {
        out.push(sig[i])
        i = i + 1
    }
    amor arr[int] head = []
    pngBe32(head, w)
    pngBe32(head, h)
    head.push(8)                                  // bit depth
    if channels == 4 { head.push(6) } else { head.push(2) }
    head.push(0)                                  // compression
    head.push(0)                                  // filter method
    head.push(0)                                  // no interlace
    arr[int] ihdr = head.splice(0, head.length)
    pngChunk(out, 73, 72, 68, 82, ihdr)           // IHDR
    pngChunk(out, 73, 68, 65, 84, z)              // IDAT
    arr[int] empty = []
    pngChunk(out, 73, 69, 78, 68, empty)          // IEND
    return out.splice(0, out.length)
}
