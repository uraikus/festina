"""runtime.md phase 7, slice 9a: PNG encoding in Festina.

What Cairo's writer did for `save`, `saveCanvas`, an image bound to a
database column and a clip's bytes is now deflate.f and pngenc.f. The
oracle for an encoder is every other program's DECODER, and the size of
what a mature one makes:

* deflate.f's output is read by Python's zlib (an independent inflater) to
  the exact input, over inputs chosen to reach each kind of block (stored,
  fixed, dynamic), long matches, the whole window, and the code-length
  runs;
* its size is held to zlib's own at the default level -- 1.03x at the very
  worst, over text, runs, noise, gradients and a real font;
* a PNG made by pngenc.f is read by `_png_raw`, which has its own
  inflater and unfilterer, back to the exact samples, and its chunks are
  parsed here with Python's CRC-32;
* the same picture saved through the runtime is the pixels the language
  says it has (`toPixels`), RGB when it has no transparency and RGBA when it
  has, and not much bigger than Cairo's file for the same picture.
"""
import os
import random
import shutil
import struct
import subprocess
import sys
import zlib

import pytest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from tests.test_codegen import _png_raw   # noqa: E402

_DEFLATE = r"""
import deflate.f
blob raw = 'in.bin'
arr[int] bytes = []
int i = 0
while i < raw.length {
    bytes.push(raw.byteAt(i))
    i = i + 1
}
arr[int] z = zlibCompress(bytes)
amor arr[text] parts = []
i = 0
while i < z.length {
    parts.push(z[i].toText())
    i = i + 1
}
arr[text] plain = parts.splice(0, parts.length)
log(plain.join(' '))
"""

_PNG = r"""
import pngenc.f
blob raw = 'in.bin'
arr[int] bytes = []
int i = 0
while i < raw.length {
    bytes.push(raw.byteAt(i))
    i = i + 1
}
arr[int] png = pngEncode(bytes, argv[1].toInt(), argv[2].toInt(), argv[3].toInt())
amor arr[text] parts = []
i = 0
while i < png.length {
    parts.push(png[i].toText())
    i = i + 1
}
arr[text] plain = parts.splice(0, parts.length)
log(plain.join(' '))
"""


def _build(tmp_path_factory, source, components):
    from festina import cli
    from festina import imports as imports_mod
    from tests.conftest import compile_file_or_skip, _require_c_compiler
    d = tmp_path_factory.mktemp("enc")
    for comp in components:
        shutil.copy(os.path.join(imports_mod.RUNTIME_COMPONENT_DIR, comp), d / comp)
    (d / "main.f").write_text(source, encoding="utf-8")
    compile_file_or_skip(cli, str(d / "main.f"), str(d / "prog"), cc=_require_c_compiler())
    return d


@pytest.fixture(scope="module")
def deflate_prog(tmp_path_factory):
    return _build(tmp_path_factory, _DEFLATE, ("deflate.f",))


@pytest.fixture(scope="module")
def png_prog(tmp_path_factory):
    return _build(tmp_path_factory, _PNG, ("pngenc.f", "deflate.f", "checksums.f"))


def _deflate(d, data):
    (d / "in.bin").write_bytes(data)
    r = subprocess.run([str(d / "prog")], cwd=d, capture_output=True, text=True, timeout=300)
    assert r.returncode == 0, r.stderr + r.stdout
    return bytes(int(x) for x in r.stdout.split())


def _png(d, w, h, ch, data):
    (d / "in.bin").write_bytes(data)
    r = subprocess.run([str(d / "prog"), str(w), str(h), str(ch)], cwd=d, capture_output=True,
                       text=True, timeout=300)
    assert r.returncode == 0, r.stderr + r.stdout
    return bytes(int(x) for x in r.stdout.split())


# ---- deflate.f against zlib -------------------------------------------

_FONT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                     "runtime", "fonts", "DejaVuSans.ttf")


def _rng(seed):
    return random.Random(seed)


def _noise(seed, n, choices=None):
    """n pseudo-random bytes from one generator (a generator made inside
    the expression would give n copies of its first value)."""
    r = random.Random(seed)
    if choices is None:
        return bytes(r.randrange(256) for _ in range(n))
    return bytes(r.choice(choices) for _ in range(n))


_CASES = {
    "empty": b"",
    "one byte": b"a",
    "short repeat": b"hello hello hello hello",
    "zeros": bytes(100000),
    "one long run then noise": bytes(70000) + _noise(1, 3000),
    "text": b"The quick brown fox jumps over the lazy dog. " * 2000,
    "noise": _noise(2, 30000),
    "few symbols": _noise(3, 60000, [0, 0, 0, 1, 2, 255]),
    "gradient": bytes((i * 7) % 256 for i in range(80000)),
    "two alphabets": _noise(4, 20000, b"ab") + _noise(5, 20000),
    "far matches": _noise(6, 30000) * 2,
    "matches at the window's edge": (_noise(7, 32768) + _noise(8, 10)) * 2,
    "every length": b"".join(b"x" * n + b"y" for n in range(1, 300)),
    "a real font": open(_FONT, "rb").read()[:200000],
    # symbol k appears Fibonacci(k) times: an optimal Huffman code for it is
    # twenty-odd bits deep, which a DEFLATE code may not be
    "fibonacci frequencies": b"".join(bytes([k]) * f for k, f in enumerate(
        [1, 1, 2, 3, 5, 8, 13, 21, 34, 55, 89, 144, 233, 377, 610, 987, 1597, 2584, 4181, 6765, 10946, 17711])),
}


@pytest.mark.parametrize("name", list(_CASES))
def test_deflate_is_read_back_by_zlib_and_not_much_bigger(deflate_prog, name):
    data = _CASES[name]
    z = _deflate(deflate_prog, data)
    assert zlib.decompress(z) == data, name
    ref = len(zlib.compress(data, 6))
    assert len(z) <= ref * 1.03 + 8, (name, len(z), ref)


def test_deflate_uses_every_kind_of_block(deflate_prog):
    """The inputs above reach stored, fixed and dynamic blocks: read the
    block types out of the streams."""
    def kinds(z):
        # first block header: BFINAL, BTYPE after the 2-byte zlib header
        out = set()
        bits = int.from_bytes(z[2:6], "little")
        out.add((bits >> 1) & 3)
        return out
    seen = set()
    for name in ("noise", "short repeat", "text", "empty", "one byte"):
        seen |= kinds(_deflate(deflate_prog, _CASES[name]))
    assert seen == {0, 1, 2}, seen


def test_a_million_bytes_is_fast_enough(deflate_prog):
    import time
    data = (b"png row of pixels " * 5000 + _noise(9, 900000))[:1000000]
    t = time.time()
    z = _deflate(deflate_prog, data)
    assert time.time() - t < 20
    assert zlib.decompress(z) == data


# ---- pngenc.f --------------------------------------------------------

def _photo(w, h, ch, seed=3):
    r = _rng(seed)
    return bytes(min(255, max(0, (x * 3 + y * 2 + c * 40 + r.randrange(-6, 7)) % 256))
                 for y in range(h) for x in range(w) for c in range(ch))


def _flat(w, h, ch):
    return bytes([200, 50, 50, 255][:ch]) * (w * h)


def _sprite(w, h, ch):
    d = bytearray(_flat(w, h, ch))
    for y in range(h // 4, h * 3 // 4):
        for x in range(w // 4, w * 3 // 4):
            for c in range(ch):
                d[(y * w + x) * ch + c] = (x * 5 + c * 60) % 256
    return bytes(d)


def _chunks(png):
    assert png[:8] == b"\x89PNG\r\n\x1a\n"
    at, out = 8, []
    while at < len(png):
        n, = struct.unpack(">I", png[at:at + 4])
        t = png[at + 4:at + 8]
        body = png[at + 8:at + 8 + n]
        crc, = struct.unpack(">I", png[at + 8 + n:at + 12 + n])
        assert crc == zlib.crc32(t + body) & 0xFFFFFFFF, (t, "CRC")
        out.append((t, body))
        at += 12 + n
    return out


@pytest.mark.parametrize("w,h,ch,make", [
    (1, 1, 3, _photo), (1, 1, 4, _photo), (7, 5, 4, _photo), (64, 48, 4, _photo),
    (64, 48, 3, _photo), (300, 200, 4, _photo), (200, 100, 4, lambda w, h, c: _flat(w, h, c)),
    (200, 100, 3, _sprite), (100, 100, 4, lambda w, h, c: os.urandom(w * h * c)),
    (1, 400, 4, _photo), (400, 1, 3, _photo), (800, 600, 4, _sprite),
])
def test_a_png_reads_back_to_the_samples(png_prog, tmp_path, w, h, ch, make):
    data = make(w, h, ch)
    png = _png(png_prog, w, h, ch, data)
    chunks = _chunks(png)
    assert [c[0] for c in chunks] == [b"IHDR", b"IDAT", b"IEND"]
    assert struct.unpack(">IIBBBBB", chunks[0][1]) == (w, h, 8, 6 if ch == 4 else 2, 0, 0, 0)
    (tmp_path / "o.png").write_bytes(png)
    W, H, stride, bpp, out = _png_raw(str(tmp_path / "o.png"))
    assert (W, H, bpp) == (w, h, ch)
    got = bytes(out[y * stride + x] for y in range(H) for x in range(W * bpp))
    assert got == data


def test_every_filter_is_used_and_read_back(png_prog, tmp_path):
    """A picture whose rows each favour a different filter: horizontal
    ramps (Sub), vertical ramps (Up), diagonal (Average/Paeth), flat (None)."""
    w, h = 64, 60
    rows = []
    for y in range(h):
        kind = y // 12
        row = bytearray()
        for x in range(w):
            if kind == 0:
                v = x * 4
            elif kind == 1:
                v = y * 4
            elif kind == 2:
                v = (x + y) * 2
            elif kind == 3:
                v = 99
            else:
                v = (x * y) % 256
            row += bytes([v % 256, (v + 30) % 256, (255 - v) % 256])
        rows.append(bytes(row))
    data = b"".join(rows)
    png = _png(png_prog, w, h, 3, data)
    raw = zlib.decompress(_chunks(png)[1][1])
    types = {raw[y * (w * 3 + 1)] for y in range(h)}
    assert len(types) >= 3, types
    (tmp_path / "o.png").write_bytes(png)
    W, H, stride, bpp, out = _png_raw(str(tmp_path / "o.png"))
    assert bytes(out[y * stride + x] for y in range(H) for x in range(W * bpp)) == data


@pytest.mark.parametrize("args", [(0, 4, 4), (4, 0, 4), (4, 4, 2), (4, 4, 5)])
def test_a_request_it_cannot_carry_out_answers_nothing(png_prog, args):
    w, h, ch = args
    assert _png(png_prog, w, h, ch, bytes(w * h * ch)) == b""


def test_the_wrong_amount_of_pixels_answers_nothing(png_prog):
    assert _png(png_prog, 4, 4, 4, bytes(10)) == b""


def test_a_png_is_not_much_bigger_than_zlib_would_make_the_same_scanlines(png_prog, tmp_path):
    """The filter choice earns its keep: a photographic picture's PNG is
    smaller than its unfiltered zlib stream."""
    w, h = 300, 200
    data = _photo(w, h, 4)
    png = _png(png_prog, w, h, 4, data)
    unfiltered = b"".join(b"\0" + data[y * w * 4:(y + 1) * w * 4] for y in range(h))
    assert len(png) < len(zlib.compress(unfiltered, 6))


# ---- through the runtime ---------------------------------------------

def _runtime_program(tmp_path, cli_mod, w, h, mode):
    """Build a w x h picture from pixels (no drawing, so Cairo's writer and
    this one are given the identical surface), save it, and print what
    `toPixels` says it holds."""
    from tests.test_text_wired import _compile
    src = f"""int SEED = 4711
int func rnd(n:int) {{
    SEED = ((SEED * 1103515245) + 12345) % 2147483648
    return Math.floorDiv(SEED, 65536) % n
}}
arr[int] px = []
int i = 0
while i < {w} * {h} {{
    int x = i % {w}
    int y = Math.floorDiv(i, {w})
    int a = 255
    if '{mode}' == 'alpha' {{ a = rnd(256) }}
    if '{mode}' == 'corner' && x < {w} / 4 && y < {h} / 4 {{ a = 0 }}
    if '{mode}' == 'one' && x == 1 && y == 1 {{ a = 254 }}
    px.push((x * 5 + y) % 256)
    px.push((y * 3 + rnd(40)) % 256)
    px.push(rnd(256))
    px.push(a)
    i = i + 1
}}
img a = imageFromPixels(px, {w}, {h})
int started = now()
log(a.save('o.png'))
int saveMs = now() - started
arr[int] back = a.toPixels()
amor arr[text] parts = []
i = 0
while i < back.length {{
    parts.push(back[i].toText())
    i = i + 1
}}
arr[text] plain = parts.splice(0, parts.length)
log(plain.join(' '))
log(saveMs)
"""
    return _compile(tmp_path, cli_mod, src, name=f"p_{mode}_{w}x{h}")


_LAST_SAVE_MS = [0]


def _run_saving(tmp_path, prog, cairo=False):
    env = dict(os.environ, DISPLAY="")
    env.pop("FESTINA_CAIRO_DRAW", None)
    if cairo:
        env["FESTINA_CAIRO_DRAW"] = "1"
    d = tmp_path / ("cairo" if cairo else "ours")
    d.mkdir(exist_ok=True)
    r = subprocess.run([prog], cwd=d, capture_output=True, text=True, timeout=300, env=env)
    assert r.returncode == 0, r.stdout + r.stderr
    lines = r.stdout.splitlines()
    assert lines[0] == "true"
    _LAST_SAVE_MS[0] = int(lines[2]) if len(lines) > 2 else -1
    return d / "o.png", [int(t) for t in lines[1].split()]


def _decode(path):
    w, h, stride, bpp, out = _png_raw(str(path))
    px = []
    for y in range(h):
        for x in range(w):
            o = y * stride + x * bpp
            px += list(out[o:o + 3]) + ([out[o + 3]] if bpp == 4 else [255])
    return w, h, bpp, px


@pytest.mark.parametrize("mode,w,h,bpp", [
    ("opaque", 64, 48, 3), ("corner", 64, 48, 4), ("alpha", 64, 48, 4), ("one", 20, 20, 4),
    ("opaque", 1, 1, 3), ("alpha", 1, 1, 4), ("alpha", 300, 200, 4)])
def test_a_saved_image_is_the_pixels_the_language_says_it_has(tmp_path, cli_mod, mode, w, h, bpp):
    prog = _runtime_program(tmp_path, cli_mod, w, h, mode)
    path, truth = _run_saving(tmp_path, prog)
    W, H, got_bpp, px = _decode(path)
    assert (W, H) == (w, h)
    assert got_bpp == bpp, "an opaque picture is RGB, one with any transparency RGBA"
    assert px == truth


@pytest.mark.parametrize("mode,w,h", [("opaque", 64, 48), ("corner", 64, 48), ("alpha", 64, 48),
                                      ("alpha", 300, 200), ("one", 20, 20)])
def test_this_encoder_and_cairos_give_the_same_pixels_and_a_similar_size(tmp_path, cli_mod, mode, w, h):
    """The same surface, saved by each: the decoded pictures are identical
    (so the unpremultiplying is Cairo's, rounding and all), and the file is
    no more than a quarter bigger -- in practice it is smaller."""
    prog = _runtime_program(tmp_path, cli_mod, w, h, mode)
    ours, truth = _run_saving(tmp_path, prog)
    cairo, _ = _run_saving(tmp_path, prog, cairo=True)
    assert _decode(ours) == _decode(cairo)
    assert os.path.getsize(ours) <= os.path.getsize(cairo) * 1.25, (os.path.getsize(ours), os.path.getsize(cairo))


def test_the_canvas_and_a_clip_and_a_database_column_are_saved_the_same_way(tmp_path, cli_mod):
    from tests.test_text_wired import _compile
    src = """color red = '#c83232'
color blu = '#3232c8'
clearCanvas()
fillStyle(red)
drawRect(0, 0, 200, 100)
fillAlpha(0.5)
fillStyle(blu)
drawCircle(100, 50, 30)
log(saveCanvas('canvas.png'))
img whole = saveCanvas()
img piece = whole.clip(20, 10, 120, 70)
log(piece.save('piece.png'))
arr[int] back = piece.toPixels()
amor arr[text] parts = []
int i = 0
while i < back.length {
    parts.push(back[i].toText())
    i = i + 1
}
arr[text] plain = parts.splice(0, parts.length)
log(plain.join(' '))
"""
    prog = _compile(tmp_path, cli_mod, src, name="canvas")
    d = tmp_path / "o"
    d.mkdir()
    r = subprocess.run([prog], cwd=d, capture_output=True, text=True, timeout=300, env=dict(os.environ, DISPLAY=""))
    assert r.returncode == 0, r.stderr
    lines = r.stdout.splitlines()
    assert lines[:2] == ["true", "true"]
    W, H, bpp, px = _decode(d / "piece.png")
    assert (W, H) == (120, 70) and bpp == 3, "the clip is all inside the opaque part: RGB"
    assert px == [int(t) for t in lines[2].split()]
    W, H, bpp, cpx = _decode(d / "canvas.png")
    assert (W, H) == (800, 600) and bpp == 4
    assert cpx[(50 * 800 + 5) * 4:(50 * 800 + 5) * 4 + 4] == [200, 50, 50, 255]


def test_a_large_picture_saves_in_reasonable_time(tmp_path, cli_mod):
    import time
    prog = _runtime_program(tmp_path, cli_mod, 1600, 1200, "alpha")
    t = time.time()
    path, truth = _run_saving(tmp_path, prog)
    whole = time.time() - t
    # What is timed is the save itself, from inside the program: the rest
    # of the program builds and prints 7.7 million numbers, which says
    # nothing about the encoder (and took 3 minutes on a Windows runner,
    # where the save was not the slow part -- see the numbers in a failure).
    saved_ms = _LAST_SAVE_MS[0]
    assert saved_ms < 30000, f"save took {saved_ms} ms (whole program {whole:.0f} s)"
    assert _decode(path)[3] == truth


def test_the_filter_that_makes_the_rows_cheapest_is_the_one_chosen(png_prog, tmp_path):
    """Rows that fall by one a pixel: Sub gives a run of 255s -- minus one,
    to a decoder, and the cheapest bytes there are -- while None leaves
    values near 200. The heuristic must read 255 as a small number."""
    w, h = 80, 16
    data = b"".join(bytes([200 - x, 200 - x, 200 - x]) for _ in range(h) for x in range(w))
    png = _png(png_prog, w, h, 3, data)
    raw = zlib.decompress(_chunks(png)[1][1])
    types = [raw[y * (w * 3 + 1)] for y in range(h)]
    assert types[0] == 1 and set(types[1:]) <= {1, 2, 4}, types
    assert len(png) < 200
