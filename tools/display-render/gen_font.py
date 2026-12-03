import gzip
import sys
from PIL import PcfFontFile


def glyphs(path, first, last):
    with gzip.open(path, "rb") as fp:
        pcf = PcfFontFile.PcfFontFile(fp)
    out = {}
    for code in range(first, last + 1):
        g = pcf.glyph[code]
        if g is None:
            out[code] = None
            continue
        (dx, dy), (x0, y0, x1, y1), (sx0, sy0, sx1, sy1), im = g
        out[code] = (x0, y0, x1, y1, im)
    return pcf, out


def emit(name, path, cellw, cellh, ascent, first=32, last=126):
    pcf, gs = glyphs(path, first, last)
    rows = []
    for code in range(first, last + 1):
        bits = [0] * cellh
        g = gs[code]
        if g is not None:
            x0, y0, x1, y1, im = g
            w, h = im.size
            top = ascent + y0
            for yy in range(h):
                for xx in range(w):
                    if im.getpixel((xx, yy)):
                        cx = x0 + xx
                        cy = top + yy
                        if 0 <= cx < cellw and 0 <= cy < cellh:
                            bits[cy] |= 0x80 >> cx
        rows.append(bits)
    lines = ["constexpr uint8_t %s[%d][%d] = {" % (name, last - first + 1, cellh)]
    for bits in rows:
        lines.append("    {" + ",".join("0x%02x" % b for b in bits) + "},")
    lines.append("};")
    return "\n".join(lines)


def main():
    src, dst = sys.argv[1], sys.argv[2]
    parts = ["#ifndef ALOOP_DISPLAY_FONT_DATA_H", "#define ALOOP_DISPLAY_FONT_DATA_H", "", "#include <cstdint>", "",
             "namespace aloop {", ""]
    parts.append(emit("kFont5x7", src + "/5x7.pcf.gz", 5, 7, 6))
    parts.append("")
    parts.append(emit("kFont6x13", src + "/6x13B.pcf.gz", 6, 13, 10))
    parts += ["", "}", "", "#endif", ""]
    with open(dst, "w") as f:
        f.write("\n".join(parts))


main()
