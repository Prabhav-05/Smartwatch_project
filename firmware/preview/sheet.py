import sys, os, zlib, struct
src, dst, cols, scale = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
names = sys.argv[5:]
W, H, GAP = 128 * scale, 96 * scale, 6
rows = (len(names) + cols - 1) // cols
SW, SH = cols * W + (cols + 1) * GAP, rows * H + (rows + 1) * GAP
img = bytearray([40]) * (SW * SH)  # dark gray background between tiles
for i, n in enumerate(names):
    raw = open(os.path.join(src, n + ".raw"), "rb").read()
    ox = GAP + (i % cols) * (W + GAP); oy = GAP + (i // cols) * (H + GAP)
    for y in range(96):
        for x in range(128):
            v = raw[y * 128 + x] * 17
            for dy in range(scale):
                row = (oy + y * scale + dy) * SW + ox + x * scale
                img[row:row + scale] = bytes([v]) * scale
def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
body = b"".join(b"\x00" + bytes(img[y * SW:(y + 1) * SW]) for y in range(SH))
png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", SW, SH, 8, 0, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(body, 9)) + chunk(b"IEND", b"")
open(dst, "wb").write(png)
print(dst, SW, SH)
