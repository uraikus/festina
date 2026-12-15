// runtime.md phase 7, slice 9a: PNGs written by pngenc.f.
//
// What it exercises: the pixel array C builds for every encode and
// releases, the byte array the encoder hands back and C releases, the
// component's global tables (hash heads and chains, the symbol arrays)
// reused call after call, an image's cached bytes freed when it is drawn
// on or resized, opaque (RGB) and transparent (RGBA) pictures, one pixel
// and a few hundred, the canvas, a clip, and the file written each time.

// a small canvas: the program runs under AddressSanitizer, and the encoder's
// arrays are 8 bytes a byte
setClientWidth(160)
setClientHeight(100)
img layer = blankImage(90, 60)
color red = '#c83232'
color blu = '#3232c8'
int ok = 0
int i = 0
while i < 12 {
    fillStyle(red)
    layer.drawRect(i % 30, 5, 40, 30)
    fillAlpha(0.5)
    fillStyle(blu)
    layer.drawCircle(30 + (i % 40), 30, 15)
    fillAlpha(1.0)
    if layer.save('churn.png') { ok = ok + 1 }
    img piece = layer.clip(i % 10, 0, 50, 40)
    if piece.save('piece.png') { ok = ok + 1 }
    piece.resize(7 + (i % 20), 5 + (i % 9))
    if piece.save('small.png') { ok = ok + 1 }
    img dot = blankImage(1, 1)
    if dot.save('dot.png') { ok = ok + 1 }
    clearCanvas()
    fillStyle(red)
    drawRect(0, 0, 120, 80)
    if saveCanvas('canvas.png') { ok = ok + 1 }
    i = i + 1
}
log(ok == 60)
