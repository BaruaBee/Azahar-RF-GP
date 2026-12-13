"""Build a compact Citra base and a separate OFL Chinese supplement. Python 3 + Pillow + numpy."""
from pathlib import Path
from hashlib import sha256
from struct import pack, pack_into, unpack_from
import re
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont

root = Path(__file__).resolve().parents[2]
out = root / 'src/android/app/src/main/assets/font1'
out.mkdir(exist_ok=True)
source = Path(sys.argv[1])
assert sha256(source.read_bytes()).hexdigest() == 'a3041811a78c361b1de50f953c805e0244951c21c5bd412f7232ef0d899af0da'


def unpack_standard():
    header = root / 'externals/open_source_archives/include/shared_font.app.romfs.h'
    rom = bytes.fromhex(''.join(re.findall(r'0x([0-9a-fA-F]{2})', header.read_text())))
    assert rom[160] == 0x11
    size = int.from_bytes(rom[161:164], 'little')
    pos, data = 164, bytearray()
    while len(data) < size:
        flags = rom[pos]
        pos += 1
        for bit in range(7, -1, -1):
            if len(data) >= size:
                break
            if not flags >> bit & 1:
                data.append(rom[pos])
                pos += 1
                continue
            tag = rom[pos] >> 4
            width = {0: 3, 1: 4}.get(tag, 2)
            value = int.from_bytes(rom[pos:pos + width], 'big')
            pos += width
            count = {0: (value >> 12) + 17, 1: ((value >> 12) & 65535) + 273}.get(tag, tag + 1)
            for _ in range(count):
                data.append(data[-1 - (value & 4095)])
    assert len(data) == size and data[:4] == b'CFNT'
    return data


def characters(codec, first, last):
    # In Big5, the first block is the common-use set, in dictionary order.
    for lead in range(first, last + 1):
        for low in range(64, 255):
            text = bytes((lead, low)).decode(codec, errors='ignore')
            if len(text) == 1 and 0x4e00 <= ord(text) <= 0x9fff:
                yield ord(text)


f = unpack_standard()
cwdh, cmap = unpack_from('<II', f, 40)
assert unpack_from('<4BI6HI', f, 60) == (24, 30, 25, 24, 2048, 1501, 11, 5, 1, 128, 32, 8192)
assert unpack_from('<H', f, cmap + 4)[0] == 2
mapping = dict(unpack_from('<HH', f, cmap + 14 + i * 4) for i in range(unpack_from('<H', f, cmap + 12)[0]))
assert len(mapping) == 7479 and max(mapping.values()) == 7499
gb = list(characters('gb2312', 0xb0, 0xf7))
big = list(characters('big5', 0xa4, 0xf9))
assert len(gb) == 6763
# Keep the standard symbols, punctuation, kana, and controller icons. Put
# ideographs in a contiguous run beginning at a tile-row boundary. A single
# typeface for all Han avoids alternating stroke weights within one line.
old = mapping
non_han = [c for c in old if not 0x4e00 <= c <= 0x9fff]
han = [c for c in old if 0x4e00 <= c <= 0x9fff]
common = list(map(ord, '話鏡爾緹體驗開關遊戲選擇裝備設定難點擊螢幕戰鬥敵隊龍馬說這裡過還麼讓為嗎與時會劍靈樂飛場對應鍵讀檔儲檢圖鑑寶劃記錄當無線繼續實現獲勝敗離結歸聽聲畫質讓謝歡迎請選擇開始後續關閉傷害數量購買賣變換傳說進階轉換獎勵確定取消連線網絡儲存資料餘額幫助視覺觸控顯示頭髮雙擊發動夢運氣風險動畫學習能力測試體驗練習模式挑戰關卡時間異常飛行移動方向鍵調整廣場對話闖關離開遊戲救援結束敵軍護盾奧義觀察記憶強度聲音預設設定選項'))
extras = list(dict.fromkeys(han + gb + common + big))[:11450]
assert len(extras) == 11450 and len(non_han) == 1135 and all(0x4e00<=c<=0x9fff for c in extras)
mapping = {code: i for i, code in enumerate(non_han)}
alternate = mapping[next(c for c,i in old.items() if i == unpack_from('<H', f, 30)[0])]

# Each 256x256 A4 sheet fits 12 columns x 11 rows. Keep the original
# logical line height, ascent and advances separate from the bitmap size.
W, H, COLS, ROWS, COUNT = 20, 22, 12, 11, 96
PER_SHEET = COLS * ROWS
HAN_START = 9 * PER_SHEET
assert len(non_han) <= HAN_START and HAN_START + len(extras) <= COUNT * PER_SHEET
sheets = np.zeros((COUNT, 256, 256), dtype='u1')
widths = bytearray(COUNT * PER_SHEET * 3)


def place(index, img, left, advance):
    width = img.shape[1]
    assert img.shape[0] == H and 0 <= width <= W
    assert 0 <= left <= left + width <= advance <= 24
    y, x = divmod(index % PER_SHEET, COLS)
    x, y = x * (W + 1) + 1, y * (H + 1) + 1
    sheets[index // PER_SHEET, y:y + H, x:x + width] = img
    pack_into('<bBB', widths, index * 3, left, width, advance)


# PICA A4: Morton order within each 8 x 8 tile, even pixels in the low nibble.
raw = np.frombuffer(f, dtype='u1', count=1501 * 2048, offset=8192)
axes = (0, 1, 3, 5, 7, 2, 4, 6, 8)
pixels = np.stack([raw & 15, raw >> 4], axis=-1).reshape(1501, 4, 16, 2, 2, 2, 2, 2, 2)
pixels = pixels.transpose(axes).reshape(1501, 32, 128)
def old_metrics(i):
    # The final glyph falls outside the original CWDH and uses FINF defaults.
    first, last = unpack_from('<HH', f, cwdh)
    pos = cwdh + 8 + (i - first) * 3 if first <= i <= last else 32
    return unpack_from('<bBB', f, pos)


def quantize(img):
    return ((np.asarray(img).astype('u2') + 8) // 17).astype('u1')


for code, slot in mapping.items():
    i = old[code]
    left, width, advance = old_metrics(i)
    x = (i % 5) * 25
    cell = pixels[i // 5, :30, x:x + 24]
    # Advance controls layout, not the source rectangle. Some combining
    # marks live entirely beyond it. Only the standard i and double acute
    # have detached stray ink in the far right of their source cells.
    if code in (0x0069, 0x02dd):
        occupied = np.flatnonzero(cell.any(axis=0))
        gaps = [(a, b) for a, b in zip(occupied, occupied[1:])
                if a < advance <= b and b - a > 4]
        assert len(gaps) == 1, hex(code)
        cell = cell[:, :gaps[0][1]]
    if code == 0xad:
        # The source soft hyphen has a missing-glyph box.
        cell = np.zeros((30, advance), dtype='u1')
        cell[14:16, 2:-2] = 15
    ys, xs = np.where(cell > 0)
    if not len(xs) or not width:
        place(slot, np.zeros((H, 0), dtype='u1'), 0, advance)
        continue
    # Keep both sides of punctuation and button icons. Fit the entire ink
    # rectangle inside the advance, including originally negative bearings.
    lo, hi = int(xs.min()), int(xs.max()) + 1
    y0, y1 = int(ys.min()), int(ys.max()) + 1
    target = min(hi - lo, W, advance)
    height = min(y1 - y0, H)
    img = Image.fromarray(cell[y0:y1, lo:hi] * 17)
    if img.size != (target, height):
        img = img.resize((target, height), Image.Resampling.LANCZOS)
    bitmap = np.zeros((H, target), dtype='u1')
    top = max(0, min(H - height, y0 - 1))
    bitmap[top:top + height] = quantize(img)
    if advance == 24:
        bearing = round((lo + hi - target) / 2)
    else:
        bearing = left + round((width - target) / 2)
    place(slot, bitmap, max(0, min(bearing, advance - target)), advance)

font = ImageFont.truetype(str(source), 21, layout_engine=ImageFont.Layout.BASIC)
font.set_variation_by_axes([400])
for i, code in enumerate(extras, HAN_START):
    mapping[code] = i
    # Rasterize on a padded canvas before fitting, so edge strokes are never cut.
    canvas = Image.new('L', (32, 32))
    ImageDraw.Draw(canvas).text((5, 24), chr(code), fill=255, font=font, anchor='ls')
    bounds = canvas.getbbox()
    assert bounds and min(bounds[:2]) > 0 and max(bounds[2:]) < 32
    x0, y0, x1, y1 = bounds
    glyph = canvas.crop(bounds)
    width, height = min(glyph.width, W), min(glyph.height, H)
    if glyph.size != (width, height):
        glyph = glyph.resize((width, height), Image.Resampling.LANCZOS)
    bitmap = np.zeros((H, width), dtype='u1')
    top = max(0, min(H - height, y0 - 5))
    bitmap[top:top + height] = quantize(glyph)
    # Preserve the position of partial-width radicals and horizontal strokes.
    left = round((x0 + x1 - width) / 2 - 3.5)
    place(i, bitmap, max(0, min(left, 24 - width)), 24)

assert set(gb) <= mapping.keys()
tiles = sheets.reshape(COUNT, 32, 2, 2, 2, 32, 2, 2, 2).transpose(np.argsort(axes)).flatten()
atlas = (tiles[::2] | (tiles[1::2] << 4)).tobytes()
split = 9 * 32768
(out / 'supplement.a4').write_bytes(atlas[split:])
data = bytearray(8192)
data.extend(atlas[:split])
data.extend(bytes(len(atlas) - split))
wd = len(data)
data.extend(pack('<4sIHHI', b'CWDH', 16 + len(widths), 0, COUNT * PER_SHEET - 1, 0) + widths)
mp = len(data)
# A direct lookup table avoids a linear scan of thousands of entries per character.
lo, hi = min(mapping), max(mapping)
table = b''.join(pack('<H', mapping.get(c, 0xffff)) for c in range(lo, hi + 1))
table += bytes(-len(table) % 4)
data.extend(pack('<4sIHHHHI', b'CMAP', 20 + len(table), lo, hi, 1, 0, 0) + table)
data[:20] = f[:20]
pack_into('<I', data, 12, len(data))
data[20:52] = f[20:52]
pack_into('<H', data, 30, alternate)
pack_into('<III', data, 36, 60, wd + 8, mp + 8)
pack_into('<4sI4BI6HI', data, 52, b'TGLP', wd - 52, W, H, 21, 24, 32768, COUNT,
          11, COLS, ROWS, 256, 256, 8192)
assert len(data) + 128 <= 0x332000
(out / 'base.bcfnt').write_bytes(data)
print('Characters', len(mapping), 'GB2312 Han', len(gb), 'Big5 Han', len(set(big) & mapping.keys()),
      'size', len(data) + 128, 'free', 0x332000 - 128 - len(data))
