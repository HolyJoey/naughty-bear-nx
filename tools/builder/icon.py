"""The Homebrew Menu icon, from the player's own copy of the game: no game art ships with the port.

The game's nxeart (the Xbox dashboard's art for it) holds nxeslot.jpg, a 420x320 picture of the bear with the game's
logo. It is cropped, scaled to the 256x256 the Homebrew Menu shows, and stored as a baseline JPEG. Plain Python, no
extra packages. (The JPEG writer is the one from our Buckshot Roulette port.)

    python3 icon.py <nxeart> <icon.jpg>
"""

import math
import struct

SIZE = 256
CROP = (15, 0, 405, 320)  # the whole logo; a little narrower than the picture, to fill the square


# ---------------------------------------------------------------- nxeart: an STFS package

def file_from_package(package, name):
    """One file out of an STFS package (blocks of 4 KB, with blocks of hashes in between). None if it isn't there."""
    if package[:4] not in (b"PIRS", b"LIVE", b"CON "):
        return None
    for at in range(0xC000, 0xD000, 0x40):
        entry = package[at:at + 0x40]
        length = entry[0x28] & 0x3F
        if entry[:length] != name.encode():
            continue
        block = entry[0x2F] | entry[0x30] << 8 | entry[0x31] << 16
        size = struct.unpack(">I", entry[0x34:0x38])[0]
        out = bytearray()
        while len(out) < size:
            hashes = block // 170 + (1 if block >= 170 else 0)
            start = 0xC000 + (block + hashes) * 0x1000
            piece = package[start:start + min(0x1000, size - len(out))]
            if not piece:
                return None
            out += piece
            block += 1
        return bytes(out)
    return None


# ---------------------------------------------------------------- reading: baseline JPEG

ZIGZAG = [0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14,
          21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60,
          61, 54, 47, 55, 62, 63]
COS = [[(math.sqrt(0.5) if u == 0 else 1.0) * math.cos((2 * x + 1) * u * math.pi / 16) / 2 for x in range(8)]
       for u in range(8)]


def jpeg_decode(data):
    """-> (width, height, rows of RGB bytes). Baseline JPEG, any sampling, with restart markers."""
    if data[:2] != b"\xff\xd8":
        raise ValueError("not a JPEG")
    qt, huff, comps, restart = {}, {}, [], 0
    width = height = 0
    pos = 2
    while True:
        while data[pos] == 0xFF and data[pos + 1] == 0xFF:
            pos += 1
        marker = data[pos + 1]
        length = struct.unpack(">H", data[pos + 2:pos + 4])[0]
        body = data[pos + 4:pos + 2 + length]
        pos += 2 + length
        if marker == 0xDB:
            i = 0
            while i < len(body):
                precision, tid = body[i] >> 4, body[i] & 15
                n = 128 if precision else 64
                vals = struct.unpack(">64H", body[i + 1:i + 129]) if precision else body[i + 1:i + 65]
                table = [0] * 64
                for k in range(64):
                    table[ZIGZAG[k]] = vals[k]
                qt[tid] = table
                i += 1 + n
        elif marker == 0xC4:
            i = 0
            while i < len(body):
                cls_id = body[i]
                counts = body[i + 1:i + 17]
                symbols = body[i + 17:i + 17 + sum(counts)]
                codes, code, k = {}, 0, 0
                for size in range(1, 17):
                    for _ in range(counts[size - 1]):
                        codes[(size, code)] = symbols[k]
                        code += 1
                        k += 1
                    code <<= 1
                huff[cls_id] = codes
                i += 17 + sum(counts)
        elif marker == 0xC0 or marker == 0xC1:
            height, width = struct.unpack(">HH", body[1:5])
            for c in range(body[5]):
                cid, sampling, tq = body[6 + c * 3:9 + c * 3]
                comps.append({"id": cid, "h": sampling >> 4, "v": sampling & 15, "q": tq})
        elif marker in (0xC2, 0xC3) or 0xC5 <= marker <= 0xCF and marker not in (0xC8, 0xCC):
            raise ValueError("only baseline JPEG is supported")
        elif marker == 0xDD:
            restart = struct.unpack(">H", body[:2])[0]
        elif marker == 0xDA:
            for c in range(body[0]):
                cid, tables = body[1 + c * 2:3 + c * 2]
                for comp in comps:
                    if comp["id"] == cid:
                        comp["dc"], comp["ac"] = huff[tables >> 4], huff[0x10 | tables & 15]
            break
        elif marker == 0xD9:
            raise ValueError("no picture in the JPEG")

    hmax, vmax = max(c["h"] for c in comps), max(c["v"] for c in comps)
    mcux, mcuy = -(-width // (8 * hmax)), -(-height // (8 * vmax))
    for c in comps:
        c["w"], c["hgt"] = mcux * c["h"] * 8, mcuy * c["v"] * 8
        c["plane"] = bytearray(c["w"] * c["hgt"])
        c["pred"] = 0

    state = {"pos": pos, "acc": 0, "n": 0}

    def bit():
        if state["n"] == 0:
            b = data[state["pos"]]
            if b == 0xFF:
                nxt = data[state["pos"] + 1]
                if nxt == 0:
                    state["pos"] += 2
                else:  # a marker: no more data in this interval
                    b = 0
            else:
                state["pos"] += 1
            state["acc"], state["n"] = b, 8
        state["n"] -= 1
        return state["acc"] >> state["n"] & 1

    def receive(n):
        v = 0
        for _ in range(n):
            v = v << 1 | bit()
        return v

    def extend(v, n):
        return v - (1 << n) + 1 if n and v < 1 << (n - 1) else v

    def decode(table):
        code, size = 0, 0
        while size < 16:
            code = code << 1 | bit()
            size += 1
            if (size, code) in table:
                return table[(size, code)]
        raise ValueError("bad Huffman code in the JPEG")

    def block(c, bx, by):
        q = qt[c["q"]]
        coef = [0] * 64
        t = decode(c["dc"])
        c["pred"] += extend(receive(t), t)
        coef[0] = c["pred"] * q[0]
        k = 1
        while k < 64:
            rs = decode(c["ac"])
            r, s = rs >> 4, rs & 15
            if s == 0:
                if r != 15:
                    break
                k += 16
                continue
            k += r
            coef[ZIGZAG[k]] = extend(receive(s), s) * q[ZIGZAG[k]]
            k += 1
        # inverse DCT, rows then columns
        tmp = [[sum(COS[u][x] * coef[y * 8 + u] for u in range(8)) for x in range(8)] for y in range(8)]
        plane, w = c["plane"], c["w"]
        for y in range(8):
            row = (by + y) * w + bx
            for x in range(8):
                v = sum(COS[v_][y] * tmp[v_][x] for v_ in range(8)) + 128
                plane[row + x] = 0 if v < 0 else 255 if v > 255 else int(v + 0.5)

    mcus = 0
    for my in range(mcuy):
        for mx in range(mcux):
            if restart and mcus and mcus % restart == 0:
                state["n"] = 0
                while not (data[state["pos"]] == 0xFF and 0xD0 <= data[state["pos"] + 1] <= 0xD7):
                    state["pos"] += 1
                state["pos"] += 2
                for c in comps:
                    c["pred"] = 0
            for c in comps:
                for v in range(c["v"]):
                    for h in range(c["h"]):
                        block(c, (mx * c["h"] + h) * 8, (my * c["v"] + v) * 8)
            mcus += 1

    rows = []
    for y in range(height):
        line = bytearray(width * 3)
        samples = [(c["plane"], c["w"], (y * c["v"] // vmax) * c["w"], c["h"]) for c in comps]
        for x in range(width):
            vals = [p[row + x * h // hmax] for p, _, row, h in samples]
            if len(vals) == 1:
                r = g = b = vals[0]
            else:
                yy, cb, cr = vals[0], vals[1] - 128, vals[2] - 128
                r, g, b = yy + 1.402 * cr, yy - 0.344136 * cb - 0.714136 * cr, yy + 1.772 * cb
            line[x * 3:x * 3 + 3] = bytes(0 if v < 0 else 255 if v > 255 else int(v + 0.5) for v in (r, g, b))
        rows.append(line)
    return width, height, rows


def crop_scale(rows, box, size):
    """Area-average scale of box (x0, y0, x1, y1) to size x size."""
    bx0, by0, bx1, by1 = box
    w, h = bx1 - bx0, by1 - by0
    out = []
    for oy in range(size):
        y0 = by0 + oy * h // size
        y1 = max(y0 + 1, by0 + (oy + 1) * h // size)
        line = bytearray(size * 3)
        for ox in range(size):
            x0 = bx0 + ox * w // size
            x1 = max(x0 + 1, bx0 + (ox + 1) * w // size)
            n = (y1 - y0) * (x1 - x0)
            for k in range(3):
                s = 0
                for y in range(y0, y1):
                    r = rows[y]
                    for x in range(x0, x1):
                        s += r[x * 3 + k]
                line[ox * 3 + k] = (s + n // 2) // n
        out.append(line)
    return out


# ---------------------------------------------------------------- writing: baseline JPEG (4:4:4, standard Huffman tables)

Q_LUMA = [16, 11, 10, 16, 24, 40, 51, 61, 12, 12, 14, 19, 26, 58, 60, 55, 14, 13, 16, 24, 40, 57, 69, 56, 14, 17, 22,
          29, 51, 87, 80, 62, 18, 22, 37, 56, 68, 109, 103, 77, 24, 35, 55, 64, 81, 104, 113, 92, 49, 64, 78, 87, 103,
          121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99]
Q_CHROMA = [17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99, 24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99,
            99, 99, 99, 99, 99] + [99] * 32
DC_L = ([0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0], list(range(12)))
DC_C = ([0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0], list(range(12)))
AC_L = ([0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d], bytes.fromhex(
    "01020300041105122131410613516107227114328191a1082342b1c11552d1f02433627282090a161718191a25262728292a3435363738"
    "393a434445464748494a535455565758595a636465666768696a737475767778797a838485868788898a92939495969798999aa2a3a4a5"
    "a6a7a8a9aab2b3b4b5b6b7b8b9bac2c3c4c5c6c7c8c9cad2d3d4d5d6d7d8d9dae1e2e3e4e5e6e7e8e9eaf1f2f3f4f5f6f7f8f9fa"))
AC_C = ([0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77], bytes.fromhex(
    "000102031104052131061241510761711322328108144291a1b1c109233352f0156272d10a162434e125f11718191a262728292a3536"
    "3738393a434445464748494a535455565758595a636465666768696a737475767778797a82838485868788898a92939495969798999aa2"
    "a3a4a5a6a7a8a9aab2b3b4b5b6b7b8b9bac2c3c4c5c6c7c8c9cad2d3d4d5d6d7d8d9dae2e3e4e5e6e7e8e9eaf2f3f4f5f6f7f8f9fa"))


def _codes(table):
    counts, symbols = table
    codes, code, k = {}, 0, 0
    for length in range(1, 17):
        for _ in range(counts[length - 1]):
            codes[symbols[k]] = (code, length)
            code += 1
            k += 1
        code <<= 1
    return codes


def _quant(base, quality):
    s = 5000 // quality if quality < 50 else 200 - quality * 2
    return [min(255, max(1, (q * s + 50) // 100)) for q in base]


def jpeg_encode(rows, size, quality=92):
    ql, qc = _quant(Q_LUMA, quality), _quant(Q_CHROMA, quality)
    hdc = [_codes(DC_L), _codes(DC_C), _codes(DC_C)]
    hac = [_codes(AC_L), _codes(AC_C), _codes(AC_C)]
    out = bytearray()
    acc = [0, 0]  # bit buffer, bit count

    def bits(code, n):
        acc[0] = (acc[0] << n) | code
        acc[1] += n
        while acc[1] >= 8:
            byte = (acc[0] >> (acc[1] - 8)) & 255
            out.append(byte)
            if byte == 0xFF:
                out.append(0)
            acc[1] -= 8
        acc[0] &= (1 << acc[1]) - 1

    def magnitude(v):
        n = abs(v).bit_length()
        return n, (v if v >= 0 else v + (1 << n) - 1)

    # colour planes
    planes = [[[0.0] * size for _ in range(size)] for _ in range(3)]
    for y in range(size):
        r_ = rows[y]
        for x in range(size):
            r, g, b = r_[x * 3], r_[x * 3 + 1], r_[x * 3 + 2]
            planes[0][y][x] = 0.299 * r + 0.587 * g + 0.114 * b - 128
            planes[1][y][x] = -0.168736 * r - 0.331264 * g + 0.5 * b
            planes[2][y][x] = 0.5 * r - 0.418688 * g - 0.081312 * b
    prev_dc = [0, 0, 0]
    for by in range(0, size, 8):
        for bx in range(0, size, 8):
            for c in range(3):
                p, q = planes[c], (ql if c == 0 else qc)
                blk = [p[by + y][bx:bx + 8] for y in range(8)]
                tmp = [[sum(COS[u][x] * blk[y][x] for x in range(8)) for u in range(8)] for y in range(8)]
                coef = [0] * 64
                for v in range(8):
                    for u in range(8):
                        coef[v * 8 + u] = sum(COS[v][y] * tmp[y][u] for y in range(8))
                zz = [int(round(coef[ZIGZAG[i]] / q[ZIGZAG[i]])) for i in range(64)]
                d = zz[0] - prev_dc[c]
                prev_dc[c] = zz[0]
                n, m = magnitude(d)
                bits(*hdc[c][n])
                if n:
                    bits(m, n)
                run = 0
                for i in range(1, 64):
                    if zz[i] == 0:
                        run += 1
                        continue
                    while run > 15:
                        bits(*hac[c][0xF0])
                        run -= 16
                    n, m = magnitude(zz[i])
                    bits(*hac[c][(run << 4) | n])
                    bits(m, n)
                    run = 0
                if run:
                    bits(*hac[c][0x00])
    if acc[1]:
        bits((1 << (8 - acc[1])) - 1, 8 - acc[1])

    def seg(marker, body):
        return struct.pack(">BBH", 0xFF, marker, len(body) + 2) + body

    head = b"\xff\xd8" + seg(0xE0, b"JFIF\0\x01\x01\x00\x00\x01\x00\x01\x00\x00")
    head += seg(0xDB, b"\x00" + bytes(ql[i] for i in ZIGZAG) + b"\x01" + bytes(qc[i] for i in ZIGZAG))
    head += seg(0xC0, struct.pack(">BHHB", 8, size, size, 3) + b"\x01\x11\x00\x02\x11\x01\x03\x11\x01")
    for cls_id, (counts, symbols) in ((0x00, DC_L), (0x10, AC_L), (0x01, DC_C), (0x11, AC_C)):
        head += seg(0xC4, bytes([cls_id]) + bytes(counts) + bytes(symbols))
    head += seg(0xDA, b"\x03\x01\x00\x02\x11\x03\x11\x00\x3f\x00")
    return bytes(head + out + b"\xff\xd9")




def icon_from_nxeart(package):
    """The icon JPEG for the Homebrew Menu, or None if this copy has no dashboard art."""
    picture = file_from_package(package, "nxeslot.jpg")
    if not picture:
        return None
    width, height, rows = jpeg_decode(picture)
    box = CROP if (width, height) == (420, 320) else _square(width, height)
    return jpeg_encode(crop_scale(rows, box, SIZE), SIZE)


def _square(width, height):
    side = min(width, height)
    return ((width - side) // 2, (height - side) // 2, (width - side) // 2 + side, (height - side) // 2 + side)


if __name__ == "__main__":
    import sys
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    with open(sys.argv[1], "rb") as f:
        jpeg = icon_from_nxeart(f.read())
    if not jpeg:
        sys.exit("no nxeslot.jpg in " + sys.argv[1])
    with open(sys.argv[2], "wb") as f:
        f.write(jpeg)
