// claude.md #174, extended (phase 7, slice 9a): an amortized array
// reaches a function through a PARAMETER and is pushed to there, and an
// amortized local is reassigned to a fresh literal. Both used to emit a
// plain array's push and a plain array's header -- wrong, and found
// only when deflate.f's bit writer took its output buffer as `out:amor
// arr[int]`. A global `amor arr` is a separate, known gap (see
// runtime/festina/text.f) and is deliberately not in this file.
void func put(out:amor arr[int], v:int) {
    out.push(v)
}

void func fill(a:amor arr[int], b:amor arr[int], n:int) {
    int i = 0
    while i < n {
        a.push(i)
        put(b, i * 2)
        i = i + 1
    }
}

arr[int] func run() {
    amor arr[int] x = []
    amor arr[int] y = []
    fill(x, y, 5)
    x = []
    put(x, 7)
    log(x.length + y.length)
    return y.splice(0, y.length)
}

log(run().length)
