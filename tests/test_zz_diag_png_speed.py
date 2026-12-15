"""TEMPORARY diagnostic (to be deleted): where does PNG saving spend its
time on a Windows runner? Always fails, so the numbers reach the log."""
import os, shutil, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

SRC = """import pngenc.f
int SEED = 4711
int func rnd(n:int) {
    SEED = ((SEED * 1103515245) + 12345) % 2147483648
    return Math.floorDiv(SEED, 65536) % n
}
int W = 800
int H = 600
arr[int] px = []
int t0 = now()
int i = 0
while i < W * H * 4 {
    px.push(rnd(256))
    i = i + 1
}
log(`build ${now() - t0}`)
t0 = now()
arr[int] filt = pngFilterAll(px, W, H, 4)
log(`filter ${now() - t0}`)
t0 = now()
arr[int] z = zlibCompress(filt)
log(`deflate ${now() - t0}`)
t0 = now()
arr[int] png = pngEncode(px, W, H, 4)
log(`encode ${now() - t0} -> ${png.length}`)
"""


def test_diag(tmp_path, cli_mod):
    from festina import imports as im
    from tests.conftest import compile_file_or_skip, _require_c_compiler
    for c in ("pngenc.f", "deflate.f", "checksums.f"):
        shutil.copy(os.path.join(im.RUNTIME_COMPONENT_DIR, c), tmp_path / c)
    (tmp_path / "main.f").write_text(SRC)
    compile_file_or_skip(cli_mod, str(tmp_path / "main.f"), str(tmp_path / "prog"), cc=_require_c_compiler())
    r = subprocess.run([str(tmp_path / "prog")], cwd=tmp_path, capture_output=True, text=True, timeout=600)
    from tests.test_png_encode import _runtime_program, _run_saving
    import tests.test_png_encode as pe
    prog = _runtime_program(tmp_path, cli_mod, 800, 600, "alpha")
    pe._run_saving(tmp_path, prog)
    assert False, "DIAG component 800x600: " + " | ".join(r.stdout.split("\n")) + f" || save() 800x600 alpha: {pe._LAST_SAVE_MS[0]} ms"
