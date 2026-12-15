// runtime.md phase 7, slice 9a: DEFLATE compression (RFC 1951) and the
// zlib wrapper (RFC 1950), in Festina.
//
// The other half of inflate.f, and for the same reason it exists at all:
// the PNG a program saves was written by Cairo's libpng and zlib, and
// removing Cairo removes them. What is built here is what zlib's default
// level is: LZ77 with hash chains and lazy matching over a 32 KB window,
// blocks of dynamic Huffman codes (or fixed ones, or stored bytes, whichever
// that block makes smallest). It is not zlib and does not produce zlib's
// bytes; what it owes is that every inflater reads it back to the same
// bytes, and that it is not much bigger -- tests/test_deflate.py holds it to
// both, against Python's zlib.
//
// `>>` is arithmetic in Festina (specification.md 8.11), so every value
// shifted here is kept non-negative by construction, as inflate.f does.

// ---- the bit writer --------------------------------------------------
//
// DEFLATE fills each byte from its LEAST significant bit. A Huffman code,
// though, is written most-significant-bit first, which in a stream filled
// from the bottom means its bits go in reversed: the codes below are
// reversed once, when they are assigned, and written as plain bit fields.

int DFL_BUF = 0
int DFL_CNT = 0

void func dflBits(out:amor arr[int], value:int, n:int) {
    DFL_BUF = DFL_BUF | (value << DFL_CNT)
    DFL_CNT = DFL_CNT + n
    while DFL_CNT >= 8 {
        out.push(DFL_BUF & 255)
        DFL_BUF = DFL_BUF >> 8
        DFL_CNT = DFL_CNT - 8
    }
}

void func dflAlign(out:amor arr[int]) {
    if DFL_CNT > 0 {
        out.push(DFL_BUF & 255)
        DFL_BUF = 0
        DFL_CNT = 0
    }
}

// ---- length and distance codes (RFC 1951 3.2.5) ----------------------

arr[int] DFL_LBASE = [3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258]
arr[int] DFL_LEXT = [0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0]
arr[int] DFL_DBASE = [1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577]
arr[int] DFL_DEXT = [0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13]

// length 3..258 -> index into LBASE, and distance 1..32768 -> index into
// DBASE, both filled on first use.
arr[int] DFL_LCODE = []
arr[int] DFL_DCODE = []

void func dflTables() {
    if DFL_LCODE.length > 0 { return }
    int c = 0
    while c < 29 {
        int hi = 258
        if c < 28 { hi = DFL_LBASE[c + 1] - 1 }
        if c == 27 { hi = 257 }
        int l = DFL_LBASE[c]
        while l <= hi {
            while DFL_LCODE.length <= l { DFL_LCODE.push(0) }
            DFL_LCODE[l] = c
            l = l + 1
        }
        c = c + 1
    }
    DFL_LCODE[258] = 28
    c = 0
    while c < 30 {
        int hi = 32768
        if c < 29 { hi = DFL_DBASE[c + 1] - 1 }
        int d = DFL_DBASE[c]
        while d <= hi {
            while DFL_DCODE.length <= d { DFL_DCODE.push(0) }
            DFL_DCODE[d] = c
            d = d + 1
        }
        c = c + 1
    }
}

// ---- Huffman codes ---------------------------------------------------

// Code lengths, at most `limit` bits, for symbols with these frequencies.
// Symbols of frequency 0 get length 0. The lengths are Huffman's, found by
// the two-queue method over the leaves sorted by frequency, then brought
// under the limit by zlib's own adjustment (move leaves up the tree until
// the Kraft sum is whole again), so the code stays complete.
arr[int] func dflLengths(freq:arr[int], limit:int) {
    int n = freq.length
    arr[int] lens = []
    int i = 0
    while i < n {
        lens.push(0)
        i = i + 1
    }
    // the used symbols, sorted by (frequency, symbol)
    arr[int] used = []
    i = 0
    while i < n {
        if freq[i] > 0 { used.push(i) }
        i = i + 1
    }
    int m = used.length
    if m == 0 { return lens }
    if m == 1 {
        lens[used[0]] = 1
        return lens
    }
    i = 1
    while i < m {
        int v = used[i]
        int j = i
        while j > 0 && (freq[used[j - 1]] > freq[v] || (freq[used[j - 1]] == freq[v] && used[j - 1] > v)) {
            used[j] = used[j - 1]
            j = j - 1
        }
        used[j] = v
        i = i + 1
    }
    // nodes 0..m-1 are the leaves; m.. the internal nodes, made in
    // non-decreasing order of weight, so a second queue suffices.
    arr[int] weight = []
    arr[int] parent = []
    i = 0
    while i < m {
        weight.push(freq[used[i]])
        parent.push(0)
        i = i + 1
    }
    int leaf = 0
    int inner = m
    int made = 0
    while made < m - 1 {
        int a = 0
        if leaf < m && (inner >= m + made || weight[leaf] <= weight[inner]) {
            a = leaf
            leaf = leaf + 1
        } else {
            a = inner
            inner = inner + 1
        }
        int b = 0
        if leaf < m && (inner >= m + made || weight[leaf] <= weight[inner]) {
            b = leaf
            leaf = leaf + 1
        } else {
            b = inner
            inner = inner + 1
        }
        weight.push(weight[a] + weight[b])
        parent.push(0)
        parent[a] = m + made
        parent[b] = m + made
        made = made + 1
    }
    // depths, from the root (the last node) down: a parent always has a
    // higher index than its children.
    int total = (2 * m) - 1
    arr[int] depth = []
    i = 0
    while i < total {
        depth.push(0)
        i = i + 1
    }
    i = total - 2
    while i >= 0 {
        depth[i] = depth[parent[i]] + 1
        i = i - 1
    }
    // count by length, with everything past the limit counted AT the limit
    arr[int] count = []
    i = 0
    while i <= limit {
        count.push(0)
        i = i + 1
    }
    int overflow = 0
    i = 0
    while i < m {
        int d = depth[i]
        if d > limit {
            d = limit
            overflow = overflow + 1
        }
        count[d] = count[d] + 1
        i = i + 1
    }
    // zlib's gen_bitlen: each step takes one leaf at a shorter length down
    // a level and a pair at the limit up, which repays two of the overflow.
    while overflow > 0 {
        int bits = limit - 1
        while count[bits] == 0 { bits = bits - 1 }
        count[bits] = count[bits] - 1
        count[bits + 1] = count[bits + 1] + 2
        count[limit] = count[limit] - 1
        overflow = overflow - 2
    }
    // the rarest symbols take the longest lengths
    int at = 0
    int len = limit
    while len >= 1 {
        int k = count[len]
        while k > 0 {
            lens[used[at]] = len
            at = at + 1
            k = k - 1
        }
        len = len - 1
    }
    return lens
}

// The canonical codes of these lengths (RFC 1951 3.2.2), each bit-reversed
// ready for dflBits.
arr[int] func dflCodes(lens:arr[int]) {
    arr[int] count = []
    int i = 0
    while i < 16 {
        count.push(0)
        i = i + 1
    }
    i = 0
    while i < lens.length {
        count[lens[i]] = count[lens[i]] + 1
        i = i + 1
    }
    count[0] = 0
    arr[int] next = []
    int code = 0
    i = 0
    while i < 16 {
        next.push(0)
        i = i + 1
    }
    int bits = 1
    while bits < 16 {
        code = (code + count[bits - 1]) << 1
        next[bits] = code
        bits = bits + 1
    }
    arr[int] codes = []
    i = 0
    while i < lens.length {
        int len = lens[i]
        int c = 0
        if len > 0 {
            int v = next[len]
            next[len] = v + 1
            int r = 0
            int k = 0
            while k < len {
                r = (r << 1) | (v & 1)
                v = v >> 1
                k = k + 1
            }
            c = r
        }
        codes.push(c)
        i = i + 1
    }
    return codes
}

// ---- the fixed codes (RFC 1951 3.2.6) --------------------------------

arr[int] DFL_FIXED_LL = []
arr[int] DFL_FIXED_LLCODE = []
arr[int] DFL_FIXED_DCODE = []

void func dflFixed() {
    if DFL_FIXED_LL.length > 0 { return }
    int i = 0
    while i < 288 {
        int l = 8
        if i >= 144 && i < 256 { l = 9 }
        if i >= 256 && i < 280 { l = 7 }
        DFL_FIXED_LL.push(l)
        i = i + 1
    }
    DFL_FIXED_LLCODE = dflCodes(DFL_FIXED_LL)
    arr[int] dl = []
    i = 0
    while i < 30 {
        dl.push(5)
        i = i + 1
    }
    DFL_FIXED_DCODE = dflCodes(dl)
}

// ---- LZ77 ------------------------------------------------------------

int DFL_WINDOW = 32768
int DFL_MAXCHAIN = 48
int DFL_GOOD = 32                  // a match this long is not worth looking past it
int DFL_MDIST = 0
arr[int] DFL_HEAD = []
arr[int] DFL_PREV = []

int func dflHash(data:arr[int], i:int) {
    int h = ((data[i] << 10) ^ (data[i + 1] << 5) ^ data[i + 2]) * 2654435761
    return (h >> 12) & 32767
}

void func dflInsert(data:arr[int], i:int) {
    int h = dflHash(data, i)
    DFL_PREV[i & 32767] = DFL_HEAD[h]
    DFL_HEAD[h] = i
}

// The longest match for data[i..] among earlier positions in the window
// (at most DFL_MAXCHAIN candidates), its distance left in DFL_MDIST.
// Zero when there is none of at least 3.
int func dflMatch(data:arr[int], i:int, n:int, prevLen:int) {
    if i + 2 >= n { return 0 }
    int best = 0
    int bestDist = 0
    int limit = n - i
    if limit > 258 { limit = 258 }
    int cand = DFL_HEAD[dflHash(data, i)]
    int chain = DFL_MAXCHAIN
    if prevLen >= DFL_GOOD { chain = DFL_MAXCHAIN >> 2 }
    while cand >= 0 && chain > 0 {
        int dist = i - cand
        if dist > DFL_WINDOW || dist <= 0 { cand = -1 } else {
            // a longer match than the best so far has to match at its end
            if data[cand + best] == data[i + best] || best == 0 {
                int len = 0
                while len < limit && data[cand + len] == data[i + len] { len = len + 1 }
                if len > best {
                    best = len
                    bestDist = dist
                    if len >= limit { cand = -1 }
                }
            }
            if cand >= 0 {
                int nxt = DFL_PREV[cand & 32767]
                if nxt >= cand { cand = -1 } else { cand = nxt }
            }
        }
        chain = chain - 1
    }
    if best < 3 { return 0 }
    // a distance-4096 match of length 3 costs more than three literals
    if best == 3 && bestDist > 4096 { return 0 }
    DFL_MDIST = bestDist
    return best
}

// ---- one block --------------------------------------------------------

// Cost in bits of the symbols under these code lengths, extra bits included.
int func dflCost(llFreq:arr[int], dFreq:arr[int], llLens:arr[int], dLens:arr[int]) {
    int bits = 0
    int i = 0
    while i < llFreq.length {
        if llFreq[i] > 0 {
            bits = bits + (llFreq[i] * llLens[i])
            if i >= 257 { bits = bits + (llFreq[i] * DFL_LEXT[i - 257]) }
        }
        i = i + 1
    }
    i = 0
    while i < dFreq.length {
        if dFreq[i] > 0 { bits = bits + (dFreq[i] * (dLens[i] + DFL_DEXT[i])) }
        i = i + 1
    }
    return bits
}

arr[int] DFL_CLORDER = [16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15]

// The code lengths of both alphabets as the sequence a dynamic block's
// header sends: runs of equal lengths compressed with symbols 16 (repeat the
// previous 3-6 times), 17 (3-10 zeros) and 18 (11-138 zeros). Pairs of
// (symbol, extra bits value) are returned flat.
arr[int] func dflRle(lens:arr[int]) {
    arr[int] out = []
    int i = 0
    while i < lens.length {
        int v = lens[i]
        int run = 1
        while i + run < lens.length && lens[i + run] == v { run = run + 1 }
        if v == 0 && run >= 3 {
            int r = run
            if r > 138 { r = 138 }
            if r >= 11 {
                out.push(18)
                out.push(r - 11)
            } else {
                out.push(17)
                out.push(r - 3)
            }
            i = i + r
        } else if v != 0 && run >= 4 {
            out.push(v)
            out.push(0)
            int r = run - 1
            if r > 6 { r = 6 }
            out.push(16)
            out.push(r - 3)
            i = i + 1 + r
        } else {
            out.push(v)
            out.push(0)
            i = i + 1
        }
    }
    return out
}

// Emit one block of the symbols syms[from..to) -- litlen/dist pairs --
// choosing the smallest of dynamic, fixed and stored. `rawFrom`..`rawTo` is
// the input they came from, for a stored block; `last` ends the stream.
void func dflBlock(out:amor arr[int], data:arr[int], symLen:amor arr[int], symVal:amor arr[int],
                   count:int, rawFrom:int, rawTo:int, last:bool) {
    dflFixed()
    arr[int] llFreq = []
    arr[int] dFreq = []
    int i = 0
    while i < 286 {
        llFreq.push(0)
        i = i + 1
    }
    i = 0
    while i < 30 {
        dFreq.push(0)
        i = i + 1
    }
    i = 0
    while i < count {
        int l = symLen[i]
        if l == 0 {
            llFreq[symVal[i]] = llFreq[symVal[i]] + 1
        } else {
            int lc = 257 + DFL_LCODE[l]
            llFreq[lc] = llFreq[lc] + 1
            int dc = DFL_DCODE[symVal[i]]
            dFreq[dc] = dFreq[dc] + 1
        }
        i = i + 1
    }
    llFreq[256] = 1
    arr[int] llLens = dflLengths(llFreq, 15)
    arr[int] dLens = dflLengths(dFreq, 15)
    // a block with no matches still has to describe a distance code, and a
    // single code of length one is the form every inflater accepts
    int anyD = 0
    i = 0
    while i < 30 {
        if dLens[i] > 0 { anyD = anyD + 1 }
        i = i + 1
    }
    if anyD == 0 { dLens[0] = 1 }

    // the header: how many of each alphabet, and the lengths, run-length coded
    int hlit = 286
    while hlit > 257 && llLens[hlit - 1] == 0 { hlit = hlit - 1 }
    int hdist = 30
    while hdist > 1 && dLens[hdist - 1] == 0 { hdist = hdist - 1 }
    arr[int] seq = []
    i = 0
    while i < hlit {
        seq.push(llLens[i])
        i = i + 1
    }
    i = 0
    while i < hdist {
        seq.push(dLens[i])
        i = i + 1
    }
    arr[int] rle = dflRle(seq)
    arr[int] clFreq = []
    i = 0
    while i < 19 {
        clFreq.push(0)
        i = i + 1
    }
    i = 0
    while i < rle.length {
        clFreq[rle[i]] = clFreq[rle[i]] + 1
        i = i + 2
    }
    arr[int] clLens = dflLengths(clFreq, 7)
    int hclen = 19
    while hclen > 4 && clLens[DFL_CLORDER[hclen - 1]] == 0 { hclen = hclen - 1 }
    int headerBits = 14 + (hclen * 3)
    i = 0
    while i < rle.length {
        int sym = rle[i]
        headerBits = headerBits + clLens[sym]
        if sym == 16 { headerBits = headerBits + 2 }
        if sym == 17 { headerBits = headerBits + 3 }
        if sym == 18 { headerBits = headerBits + 7 }
        i = i + 2
    }
    int dynamicBits = 3 + headerBits + dflCost(llFreq, dFreq, llLens, dLens)

    arr[int] fixedD = []
    i = 0
    while i < 30 {
        fixedD.push(5)
        i = i + 1
    }
    int fixedBits = 3 + dflCost(llFreq, dFreq, DFL_FIXED_LL, fixedD)
    int rawLen = rawTo - rawFrom
    int storedBits = 1 << 40
    if rawLen <= 65535 { storedBits = 3 + 7 + 32 + (rawLen * 8) }

    int lastBit = 0
    if last { lastBit = 1 }
    if storedBits < dynamicBits && storedBits < fixedBits {
        dflBits(out, lastBit, 1)
        dflBits(out, 0, 2)
        dflAlign(out)
        out.push(rawLen & 255)
        out.push((rawLen >> 8) & 255)
        out.push((65535 - rawLen) & 255)
        out.push(((65535 - rawLen) >> 8) & 255)
        i = rawFrom
        while i < rawTo {
            out.push(data[i])
            i = i + 1
        }
        return
    }

    arr[int] useLL = DFL_FIXED_LL
    arr[int] useLLCode = DFL_FIXED_LLCODE
    arr[int] useDCode = DFL_FIXED_DCODE
    arr[int] useDLens = fixedD
    if dynamicBits <= fixedBits {
        useLL = llLens
        useLLCode = dflCodes(llLens)
        useDCode = dflCodes(dLens)
        useDLens = dLens
        dflBits(out, lastBit, 1)
        dflBits(out, 2, 2)
        dflBits(out, hlit - 257, 5)
        dflBits(out, hdist - 1, 5)
        dflBits(out, hclen - 4, 4)
        i = 0
        while i < hclen {
            dflBits(out, clLens[DFL_CLORDER[i]], 3)
            i = i + 1
        }
        arr[int] clCodes = dflCodes(clLens)
        i = 0
        while i < rle.length {
            int sym = rle[i]
            dflBits(out, clCodes[sym], clLens[sym])
            if sym == 16 { dflBits(out, rle[i + 1], 2) }
            if sym == 17 { dflBits(out, rle[i + 1], 3) }
            if sym == 18 { dflBits(out, rle[i + 1], 7) }
            i = i + 2
        }
    } else {
        dflBits(out, lastBit, 1)
        dflBits(out, 1, 2)
    }
    i = 0
    while i < count {
        int l = symLen[i]
        if l == 0 {
            int lit = symVal[i]
            dflBits(out, useLLCode[lit], useLL[lit])
        } else {
            int lc = DFL_LCODE[l]
            dflBits(out, useLLCode[257 + lc], useLL[257 + lc])
            if DFL_LEXT[lc] > 0 { dflBits(out, l - DFL_LBASE[lc], DFL_LEXT[lc]) }
            int d = symVal[i]
            int dc = DFL_DCODE[d]
            dflBits(out, useDCode[dc], useDLens[dc])
            if DFL_DEXT[dc] > 0 { dflBits(out, d - DFL_DBASE[dc], DFL_DEXT[dc]) }
        }
        i = i + 1
    }
    dflBits(out, useLLCode[256], useLL[256])
}

// ---- the entry points ------------------------------------------------

int DFL_BLOCK_SYMBOLS = 32768

// The raw DEFLATE stream of `data` (bytes 0..255).
arr[int] func deflate(data:arr[int]) {
    dflTables()
    int n = data.length
    amor arr[int] out = []
    DFL_BUF = 0
    DFL_CNT = 0
    if n == 0 {
        amor arr[int] noLen = []
        amor arr[int] noVal = []
        dflBlock(out, data, noLen, noVal, 0, 0, 0, true)
        dflAlign(out)
        return out.splice(0, out.length)
    }
    // The chains are reused call to call: built once, then only reset (a
    // plain array grows by reallocating on every push, 65,536 times).
    if DFL_HEAD.length == 0 {
        int k = 0
        while k < 32768 {
            DFL_HEAD.push(-1)
            DFL_PREV.push(-1)
            k = k + 1
        }
    }
    int i = 0
    while i < 32768 {
        DFL_HEAD[i] = -1
        DFL_PREV[i] = -1
        i = i + 1
    }
    amor arr[int] symLen = []
    amor arr[int] symVal = []
    int count = 0
    int blockFrom = 0
    i = 0
    int prevLen = 0
    int prevDist = 0
    bool pending = false           // a match found at i - 1, held back to see if i's is longer
    while i < n {
        int len = dflMatch(data, i, n, prevLen)
        int dist = DFL_MDIST
        if pending {
            if len > prevLen {
                // i's is longer: the byte before it goes out as a literal
                symLen.push(0)
                symVal.push(data[i - 1])
                count = count + 1
                if i + 2 < n { dflInsert(data, i) }
                prevLen = len
                prevDist = dist
                i = i + 1
            } else {
                symLen.push(prevLen)
                symVal.push(prevDist)
                count = count + 1
                // everything the match covers goes into the hash chains
                int stop = (i - 1) + prevLen
                int k = i
                while k < stop {
                    if k + 2 < n { dflInsert(data, k) }
                    k = k + 1
                }
                i = stop
                pending = false
                prevLen = 0
            }
        } else if len >= 3 {
            if len >= DFL_GOOD {
                symLen.push(len)
                symVal.push(dist)
                count = count + 1
                int stop = i + len
                int k = i
                while k < stop {
                    if k + 2 < n { dflInsert(data, k) }
                    k = k + 1
                }
                i = stop
            } else {
                if i + 2 < n { dflInsert(data, i) }
                prevLen = len
                prevDist = dist
                pending = true
                i = i + 1
            }
        } else {
            symLen.push(0)
            symVal.push(data[i])
            count = count + 1
            if i + 2 < n { dflInsert(data, i) }
            i = i + 1
        }
        if count >= DFL_BLOCK_SYMBOLS && !pending {
            dflBlock(out, data, symLen, symVal, count, blockFrom, i, false)
            symLen = []
            symVal = []
            count = 0
            blockFrom = i
        }
    }
    if pending {
        symLen.push(prevLen)
        symVal.push(prevDist)
        count = count + 1
    }
    dflBlock(out, data, symLen, symVal, count, blockFrom, n, true)
    dflAlign(out)
    return out.splice(0, out.length)
}

// zlib's wrapper (RFC 1950): a two-byte header, the stream, the Adler-32 of
// the original bytes, most significant byte first.
arr[int] func zlibCompress(data:arr[int]) {
    arr[int] body = deflate(data)
    amor arr[int] out = []
    out.push(120)
    out.push(156)
    int i = 0
    while i < body.length {
        out.push(body[i])
        i = i + 1
    }
    int a = 1
    int b = 0
    i = 0
    while i < data.length {
        a = (a + data[i]) % 65521
        b = (b + a) % 65521
        i = i + 1
    }
    out.push((b >> 8) & 255)
    out.push(b & 255)
    out.push((a >> 8) & 255)
    out.push(a & 255)
    return out.splice(0, out.length)
}
