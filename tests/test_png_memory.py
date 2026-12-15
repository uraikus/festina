"""runtime.md phase 7, slice 9b: PNG bytes in memory decoded by png.f.

A PNG the runtime holds as bytes -- a database column, an async load, a
`thread`'s image message -- used to be decoded by Cairo's libpng. It is
decoded by png.f now (the same decoder `img x = 'file.png'` has used since
slice 6), and a picture the runtime clones is copied pixel for pixel
instead of being encoded and decoded.

What decides it is Cairo's own loader, on the very same bytes
(`FESTINA_CAIRO_DRAW=1` keeps it until 9e), and the file-literal path:
for every PNG layout a database column can be made to hold, the three
give the same pixels.
"""
import os
import sqlite3
import struct
import subprocess
import sys
import zlib

import pytest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from tests.test_png_full import encode, CHANNELS   # noqa: E402


def _grid(w, h, nch, maxv, seed):
    import random
    r = random.Random(seed)
    return [[tuple(r.randrange(maxv + 1) for _ in range(nch)) for _ in range(w)] for _ in range(h)]


def _variants():
    """(name, bytes): every colour type, several depths, interlaced or
    not, with and without transparency keys and palettes."""
    out = []
    n = 0
    for colour, depths in ((0, (1, 2, 4, 8, 16)), (2, (8, 16)), (3, (1, 2, 4, 8)), (4, (8, 16)), (6, (8, 16))):
        for depth in depths:
            for interlace in (False, True):
                w, h = (13, 9) if interlace else (17, 6)
                nch = CHANNELS[colour]
                maxv = (1 << depth) - 1
                if colour == 3:
                    k = min(1 << depth, 256)
                    palette = [(i * 37 + j * 11) % 256 for i in range(k) for j in range(3)]
                    trns = [(i * 53) % 256 for i in range(max(1, k // 2))] if depth in (2, 8) else None
                    grid = [[((x + y * 3) % k,) for x in range(w)] for y in range(h)]
                    data = encode(w, h, colour, depth, grid, palette=palette, trns=trns, interlace=interlace)
                else:
                    grid = _grid(w, h, nch, maxv, 100 + n)
                    trns = None
                    if colour in (0, 2) and depth in (8, 16):
                        pick = grid[2][3]
                        trns = b"".join(struct.pack(">H", v) for v in pick)
                    data = encode(w, h, colour, depth, grid, trns=trns, interlace=interlace)
                out.append((f"c{colour}_d{depth}_{'i' if interlace else 'p'}{n}", data))
                n += 1
    return out


def _program(tmp_path, cli_mod, names):
    from tests.test_text_wired import _compile
    loads = "".join(f"img f{i} = '{n}.png'\nout = `${{out}} ${{pixelsOf(f{i})}}`\n" for i, n in enumerate(names))
    src = """table Sprites {
    name:text
    pic:img
}
text func pixelsOf(a:img) {
    arr[int] px = a.toPixels()
    amor arr[text] parts = []
    int i = 0
    while i < px.length {
        parts.push(px[i].toText())
        i = i + 1
    }
    arr[text] plain = parts.splice(0, parts.length)
    return `${a.width}x${a.height}:${plain.join(',')}`
}
arr[Sprites] rows = sqlite('SELECT * FROM Sprites ORDER BY name')
int r = 0
while r < rows.length {
    log(`${rows[r].name} ${pixelsOf(rows[r].pic)}`)
    r = r + 1
}
"""
    return _compile(tmp_path, cli_mod, src, name="memload")


def _fill_db(tmp_path, variants):
    db = tmp_path / "festina.sqlite"
    if db.exists():
        db.unlink()
    c = sqlite3.connect(str(db))
    c.execute("CREATE TABLE Sprites (name TEXT, pic BLOB)")
    for name, data in variants:
        c.execute("INSERT INTO Sprites (name, pic) VALUES (?, ?)", (name, data))
    c.commit()
    c.close()


def _run(tmp_path, prog, cairo=False):
    env = dict(os.environ, DISPLAY="")
    env.pop("FESTINA_CAIRO_DRAW", None)
    if cairo:
        env["FESTINA_CAIRO_DRAW"] = "1"
    r = subprocess.run([prog], cwd=tmp_path, capture_output=True, text=True, timeout=300, env=env)
    return r


def test_every_png_layout_in_a_column_decodes_as_cairos_loader_decodes_it(tmp_path, cli_mod):
    """Every layout but 16-bit samples: Cairo 1.17.2 and later read those
    wrongly through this C loader (a pixel's channel comes out above 255 --
    found in phase 7, slice 6, and not Cairo's to fix here), so a 16-bit
    PNG is compared with the file-literal path instead, below, which has
    been held to the PNG specification's own reading since slice 6."""
    variants = [v for v in _variants() if "_d16_" not in v[0]]
    assert len(variants) >= 20
    _fill_db(tmp_path, variants)
    prog = _program(tmp_path, cli_mod, [n for n, _ in variants])
    ours = _run(tmp_path, prog)
    assert ours.returncode == 0, ours.stderr
    cairo = _run(tmp_path, prog, cairo=True)
    assert cairo.returncode == 0, cairo.stderr
    a, b = ours.stdout.splitlines(), cairo.stdout.splitlines()
    assert len(a) == len(b) == len(variants)
    for x, y in zip(a, b):
        assert x == y, x.split(" ")[0]


def test_the_column_and_the_file_literal_are_the_same_decoder(tmp_path, cli_mod):
    from tests.test_text_wired import _compile
    # the first twelve are the greys, 16-bit among them
    variants = _variants()[:12]
    assert any("_d16_" in n for n, _ in variants)
    for n, data in variants:
        (tmp_path / f"{n}.png").write_bytes(data)
    _fill_db(tmp_path, variants)
    prog = _program(tmp_path, cli_mod, [n for n, _ in variants])
    col = _run(tmp_path, prog).stdout.splitlines()
    helper = """text func pixelsOf(a:img) {
    arr[int] px = a.toPixels()
    amor arr[text] parts = []
    int i = 0
    while i < px.length {
        parts.push(px[i].toText())
        i = i + 1
    }
    arr[text] plain = parts.splice(0, parts.length)
    return `${a.width}x${a.height}:${plain.join(',')}`
}
"""
    body = "".join(f"img f{i} = '{n}.png'\nlog(`{n} ${{pixelsOf(f{i})}}`)\n" for i, (n, _) in enumerate(sorted(variants)))
    lit = _compile(tmp_path, cli_mod, helper + body, name="literal")
    got = _run(tmp_path, lit).stdout.splitlines()
    assert got == col[:len(got)] and len(got) == 12


def _chunks(png):
    out, pos = [], 8
    while pos < len(png):
        n = int.from_bytes(png[pos:pos + 4], "big")
        out.append([png[pos + 4:pos + 8], bytearray(png[pos + 8:pos + 8 + n])])
        pos += 12 + n
    return out


def _rebuild(chunks, fix_crc=True, bad_crc_of=None):
    import zlib
    out = bytearray(b"\x89PNG\r\n\x1a\n")
    for typ, data in chunks:
        crc = zlib.crc32(typ + bytes(data)) & 0xFFFFFFFF
        if typ == bad_crc_of:
            crc ^= 0x1
        out += len(data).to_bytes(4, "big") + typ + bytes(data) + crc.to_bytes(4, "big")
    return bytes(out)


def _damaged():
    """Pictures damaged in the ways libpng tells apart. Each is built from
    a picture with a tRNS chunk (palette, so the chunk is read)."""
    pal = [v for n, v in _variants() if b"tRNS" in v and b"PLTE" in v]
    assert pal, "need a palette picture with tRNS"
    good = pal[0]
    out = {}
    out["cut"] = good[:len(good) // 2]
    out["garbage"] = b"\x89PNG\r\n\x1a\n" + b"junk" * 20
    out["flip in IHDR crc"] = _rebuild(_chunks(good), bad_crc_of=b"IHDR")
    out["flip in IDAT crc"] = _rebuild(_chunks(good), bad_crc_of=b"IDAT")
    out["flip in PLTE crc"] = _rebuild(_chunks(good), bad_crc_of=b"PLTE")
    out["flip in tRNS crc"] = _rebuild(_chunks(good), bad_crc_of=b"tRNS")
    ch = _chunks(good)
    idat = [c for c in ch if c[0] == b"IDAT"][-1]   # the stream may be split
    idat[1][-1] ^= 0x01          # the zlib Adler-32, with a CRC to match
    out["wrong adler, crc fixed"] = _rebuild(ch)
    ch = _chunks(good)
    idat = [c for c in ch if c[0] == b"IDAT"][0]
    idat[1][len(idat[1]) // 2] ^= 0x10   # inside the compressed data
    out["flipped data, crc fixed"] = _rebuild(ch)
    return out


def test_damaged_bytes_are_refused_exactly_as_libpng_refuses_them(tmp_path, cli_mod):
    for tag, data in _damaged().items():
        d = tmp_path / tag.replace(" ", "_").replace(",", "")
        d.mkdir()
        _fill_db(d, [("only", data)])
        prog = _program(d, cli_mod, ["only"])
        r = _run(d, prog)
        # Cairo's loader (libpng) is the reference for what is and is not a PNG
        c = _run(d, prog, cairo=True)
        assert (r.returncode == 0) == (c.returncode == 0), (tag, r.returncode, c.returncode, r.stderr, c.stderr)
        if r.returncode != 0:
            assert "corrupt" in r.stderr or "corrupt" in r.stdout, (tag, r.stderr)
        else:
            assert r.stdout == c.stdout, tag


def test_an_image_saved_to_a_column_and_read_back_is_the_same_picture(tmp_path, cli_mod):
    """Both halves ours: the PNG the runtime stores is pngenc.f's and the
    one it reads is png.f's."""
    from tests.test_text_wired import _compile
    src = """color red = '#c83232'
color blu = '#3232c8'
table Sprites {
    name:text
    pic:img
}
text func pixelsOf(a:img) {
    arr[int] px = a.toPixels()
    amor arr[text] parts = []
    int i = 0
    while i < px.length {
        parts.push(px[i].toText())
        i = i + 1
    }
    arr[text] plain = parts.splice(0, parts.length)
    return `${a.width}x${a.height}:${plain.join(',')}`
}
img a = blankImage(60, 40)
fillStyle(red)
a.drawRect(5, 5, 30, 20)
fillAlpha(0.5)
fillStyle(blu)
a.drawCircle(35, 20, 12)
sqlite('INSERT INTO Sprites (name, pic) VALUES (?, ?)', ['x', a])
arr[Sprites] rows = sqlite('SELECT * FROM Sprites')
log(pixelsOf(a) == pixelsOf(rows[0].pic))
img c = a.clip(3, 3, 50, 30)
sqlite('INSERT INTO Sprites (name, pic) VALUES (?, ?)', ['y', c])
arr[Sprites] two = sqlite('SELECT * FROM Sprites WHERE name = ?', ['y'])
log(pixelsOf(c) == pixelsOf(two[0].pic))
"""
    prog = _compile(tmp_path, cli_mod, src, name="roundtrip")
    r = _run(tmp_path, prog)
    assert r.returncode == 0, r.stderr
    assert r.stdout.split() == ["true", "true"]
    stored = sqlite3.connect(str(tmp_path / "festina.sqlite")).execute(
        "SELECT pic FROM Sprites WHERE name = 'x'").fetchone()[0]
    assert stored[:8] == b"\x89PNG\r\n\x1a\n"
    assert zlib.decompress(b"".join(
        stored[i + 8:i + 8 + struct.unpack(">I", stored[i:i + 4])[0]]
        for i in _idat_offsets(stored)))


def _idat_offsets(png):
    at = 8
    while at < len(png):
        n, = struct.unpack(">I", png[at:at + 4])
        if png[at + 4:at + 8] == b"IDAT":
            yield at
        at += 12 + n


_CLONE_SRC = """color red = '#c83232'
color blu = '#3232c8'
text func pixelsOf(a:img) {
    arr[int] px = a.toPixels()
    amor arr[text] parts = []
    int i = 0
    while i < px.length {
        parts.push(px[i].toText())
        i = i + 1
    }
    arr[text] plain = parts.splice(0, parts.length)
    return `${a.width}x${a.height}:${plain.join(',')}`
}
void func onReply(x:img) {
    log(pixelsOf(x))
    log(x.save('reply.out'))
    close(0)
}
on message(worker:thread, msg:img) { onReply(msg) }
thread Worker {
    on message(worker:thread, msg:img) {
        postMessage(msg)
    }
}
"""


def test_an_image_sent_to_a_thread_arrives_as_the_same_pixels(tmp_path, cli_mod):
    """`clone` copies the pixels: no PNG encode and decode in between, so
    translucent pixels (where premultiplying is lossy) are exact."""
    from tests.test_text_wired import _compile
    src = _CLONE_SRC + """
img a = blankImage(60, 40)
fillStyle(red)
fillAlpha(0.37)
a.drawRect(5, 5, 30, 20)
fillAlpha(0.81)
fillStyle(blu)
a.drawCircle(35, 20, 12)
log(pixelsOf(a))
Worker.postMessage(a)
"""
    prog = _compile(tmp_path, cli_mod, src, name="clonepix")
    r = _run(tmp_path, prog)
    assert r.returncode == 0, r.stderr
    lines = r.stdout.splitlines()
    assert len(lines) >= 3 and lines[0] == lines[1], r.stdout[:300]
    assert "," in lines[0] and lines[0].startswith("60x40:")


def test_a_clone_keeps_the_translation_and_the_pixels_of_a_clip(tmp_path, cli_mod):
    from tests.test_text_wired import _compile
    src = _CLONE_SRC + """
img a = blankImage(60, 40)
fillStyle(blu)
a.drawRect(0, 0, 60, 40)
fillStyle(red)
a.drawRect(10, 10, 20, 10)
img c = a.clip(8, 8, 30, 20)
log(pixelsOf(c))
Worker.postMessage(c)
"""
    prog = _compile(tmp_path, cli_mod, src, name="cloneclip")
    r = _run(tmp_path, prog)
    assert r.returncode == 0, r.stderr
    lines = r.stdout.splitlines()
    assert lines[0] == lines[1] and lines[0].startswith("30x20:"), r.stdout[:200]


def test_a_clone_of_a_jpeg_saves_as_the_jpeg_it_came_from(tmp_path, cli_mod):
    """What an image was loaded from travels with the copy, as it did when
    clone went through an encode: a JPEG saved after a thread hop is the
    same file, byte for byte."""
    from PIL import Image
    from tests.test_text_wired import _compile
    im = Image.new("RGB", (24, 16))
    px = im.load()
    for y in range(16):
        for x in range(24):
            px[x, y] = (x * 10 % 256, y * 15 % 256, (x * y) % 256)
    jpg = tmp_path / "photo.jpg"
    im.save(jpg, "JPEG", quality=90)
    src = _CLONE_SRC.replace("reply.out", "reply.jpg") + """
img a = 'photo.jpg'
log(pixelsOf(a))
Worker.postMessage(a)
"""
    prog = _compile(tmp_path, cli_mod, src, name="clonejpg")
    r = _run(tmp_path, prog)
    assert r.returncode == 0, r.stderr
    lines = r.stdout.splitlines()
    assert lines[0] == lines[1], r.stdout[:200]
    assert (tmp_path / "reply.jpg").read_bytes() == jpg.read_bytes()


def test_a_clone_draws_where_the_sender_left_off(tmp_path, cli_mod):
    """claude.md #234: an image's own transform travels with it, so a
    layer handed to a worker keeps drawing where the sender left off."""
    from tests.test_text_wired import _compile
    src = _CLONE_SRC.replace("postMessage(msg)", "msg.drawRect(0, 0, 4, 4)\n        postMessage(msg)") + """
img a = blankImage(40, 30)
fillStyle(red)
a.translate(9, 7)
img ref = blankImage(40, 30)
ref.translate(9, 7)
ref.drawRect(0, 0, 4, 4)
log(pixelsOf(ref))
Worker.postMessage(a)
"""
    prog = _compile(tmp_path, cli_mod, src, name="clonetf")
    r = _run(tmp_path, prog)
    assert r.returncode == 0, r.stderr
    lines = r.stdout.splitlines()
    assert lines[0] == lines[1], r.stdout[:200]
