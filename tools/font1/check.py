"""Decode the packaged texture in 3DS glyph order, verify coverage, and render a test strip."""
from pathlib import Path
from struct import unpack_from
import sys
import zipfile
from PIL import Image

prefix = 'assets/font1/'
if len(sys.argv) > 1:
    apk = zipfile.ZipFile(sys.argv[1])
    read = lambda name: apk.read(prefix + name)
else:
    main = Path(__file__).resolve().parents[2] / 'src/android/app/src/main'
    read = lambda name: (main / prefix / name).read_bytes()
f = bytearray(read('base.bcfnt'))
supplement = read('supplement.a4')
assert len(supplement) == 87*32768 and b'OPEN FONT LICENSE' in read('OFL.txt')
f[8192 + 9*32768:8192 + 96*32768] = supplement
assert len(f) + 128 <= 0x332000
assert unpack_from('<II', f, 12) == (len(f), 4)
tex, wd, cm = unpack_from('<III', f, 36)
cw, ch, _, _, ssize, sheets, fmt, cols, rows, w, h, offset = unpack_from('<4BI6HI', f, tex)
assert fmt == 11 and offset + ssize * sheets == wd - 8
lo, hi, method = unpack_from('<HHH', f, cm)
assert method == 1
table = unpack_from(f'<{hi-lo+1}H', f, cm+12)
mapping = {c: idx for c, idx in enumerate(table, lo) if idx != 65535}
num = len(mapping)
assert num == len(set(mapping.values())) == 12585
assert all(n in mapping for n in range(0x4e00, 0xa000) if chr(n).encode('gb2312', 'ignore'))

assert (cw, ch, cols, rows, w, h, sheets, ssize) == (20, 22, 12, 11, 256, 256, 96, 32768)
assert f[29] == 30 and f[48:51] == bytes([30,25,25])
assert unpack_from('<H', f, 30)[0] == mapping[0xe06b]
assert len(f) == unpack_from('<I', f, 12)[0]

def metric(code):
    return unpack_from('<bBB', f, wd + 8 + mapping[code]*3)


def glyph(code):
    sheet, cell = divmod(mapping[code], rows * cols)
    assert sheet < sheets
    line, col = divmod(cell, cols)
    left, width, advance = metric(code)
    assert 0 <= left <= left + width <= advance <= 24 and width <= cw, hex(code)
    pixels = bytearray(advance*f[29])
    # Also inspect pixels outside the quad and in the top/left gutter.
    for v in range(-1, ch):
        y = line * (ch+1) + 1 + v
        for u in range(-1, cw):
            x = col * (cw+1) + 1 + u
            p = (y//8)*8*w + (x//8)*64 + (x&1) + 2*(y&1) + 2*(x&2) + 4*(y&2) + 4*(x&4) + 8*(y&4)
            value = (f[offset+sheet*ssize+p//2] >> (4*(p%2))) & 15
            if v < 0 or u < 0 or u >= width:
                assert not value, (hex(code), u, v)
            else:
                pixels[(v+f[50]-f[tex+2])*advance + left + u] = 17*value
    return Image.frombytes('L', (advance, f[29]), bytes(pixels))


images = {c: glyph(c) for c in mapping}
marks = (0x0335, 0x0363, 0x0364, 0x0366)
assert all(images[c].getbbox() for c in marks)
# The top of each diaeresis must retain two separate dots.
for letter in 'ïÏ':
    dot = images[ord(letter)]
    cols = [dot.crop((x, 0, x+1, 10)).getextrema()[1] >= 85 for x in range(dot.width)]
    assert sum(b and not a for a, b in zip([False] + cols, cols)) == 2, letter
assert images[0x02dd].getbbox()[3] <= 12
assert {c for c, image in images.items() if not image.getbbox()} == {
    0x20, 0xa0, 0x0336, 0x036c, 0x3000, 0xe06c, 0xe06d, 0xe06e, 0xe06f
}
han = [c for c in mapping if 0x4e00 <= c <= 0x9fff]
assert len(han) == 11450 and all(images[c].getbbox() for c in han)
assert len({images[c].tobytes() for c in han}) == len(han)
assert all(metric(c)[2] == 24 for c in han)
assert metric(ord('i'))[2] == 6 and metric(ord('i'))[1] <= 5
assert sum(metric(ord(c))[2] for c in 'Continue') == 109
print('12585 glyph rectangles and gutters checked, 11450 distinct non-empty Han glyphs')

lines = ['新光神话 帕尔缇娜之镜', '开始游戏  选择难度  设置', '「逆転裁判」パルテナの鏡',
         '這是中文漢字與遊戲選單', 'Continue   iii   Player 1   ［！］',
         'ï  Ï  Ì  Í  ª  º  ²  ³  “ ”  ˝    ' + '   '.join(map(chr, marks)),
         'ＡＢＣ  123  \ue000 \ue001 \ue007 \ue008 \ue02e \ue030']
width = max(sum(metric(ord(c))[2] for c in line) for line in lines)
img = Image.new('L', (width+20, 12+len(lines)*30))
for row, text in enumerate(lines):
    x = 10
    for c in text:
        img.paste(images[ord(c)], (x, 6+row*30))
        x += metric(ord(c))[2]
img.resize((img.width*3,img.height*3), Image.Resampling.NEAREST).save('font12-check.png')
