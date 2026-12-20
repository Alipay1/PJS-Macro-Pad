"""Bake every Unicode mapping of Noto Sans SC into the board's shared fallback font."""
import argparse
from pathlib import Path
import struct
import zlib

import freetype

ROOT = Path(__file__).resolve().parents[1]
# Match the regular 24 px DCFA atlas (slot 5). Smaller slots sample this strike.
WIDTH, HEIGHT, BASELINE, BLOCK = 28, 35, 28, 32


def cell(face, codepoint):
    face.load_char(codepoint, freetype.FT_LOAD_RENDER | freetype.FT_LOAD_NO_HINTING)
    glyph = face.glyph
    bmp = glyph.bitmap
    w, h = bmp.width, bmp.rows
    advance = min(WIDTH, round(glyph.advance.x / 64))
    xoff = max(0, -glyph.bitmap_left)
    # A few double-em dashes and vertical marks exceed one regular cell.
    # Fit those inside it instead of dropping them or clipping a stroke.
    x = max(0, min(WIDTH - w, glyph.bitmap_left))
    y = max(0, min(HEIGHT - h, BASELINE - glyph.bitmap_top))
    pixels = bytearray(WIDTH * HEIGHT)
    src = bytes(bmp.buffer)
    for row in range(min(h, HEIGHT)):
        start = (y + row) * WIDTH + x
        offset = (row * h // min(h, HEIGHT)) * bmp.pitch
        if w <= WIDTH:
            pixels[start:start + w] = src[offset:offset + w]
        else:
            pixels[start:start + WIDTH] = bytes(src[offset + i * w // WIDTH] for i in range(WIDTH))
    # Four bits of antialiasing per pixel, first pixel in the high nibble.
    return bytes((advance, xoff)) + bytes(((a + 8) // 17 << 4) | (b + 8) // 17
                                         for a, b in zip(pixels[::2], pixels[1::2]))


def bake(source):
    face = freetype.Face(str(source))
    if face.family_name != b'Noto Sans SC':
        raise ValueError('expected the OFL Noto Sans SC variable font')
    face.set_var_design_coords([400])
    face.set_pixel_sizes(0, 24)
    codes = sorted(cp for cp, index in face.get_chars() if index)
    if len(codes) < 30000 or not set(map(ord, '言语激活')).issubset(codes):
        raise ValueError('expected a full Unicode cmap, not a UI subset')
    # MPF1: count, sorted u32 scalars, absolute u32 block offsets incl. end.
    # Each independent zlib stream holds at most 32 (advance, xoff, A4) cells.
    blocks = (len(codes) + BLOCK - 1) // BLOCK
    data = bytearray(struct.pack(f'<4sI{len(codes)}I', b'MPF1', len(codes), *codes))
    table = len(data)
    data += bytes(4 * (blocks + 1))
    for i in range(blocks):
        struct.pack_into('<I', data, table + i * 4, len(data))
        cells = b''.join(cell(face, cp) for cp in codes[i * BLOCK:(i + 1) * BLOCK])
        data += zlib.compress(cells, level=9)
    struct.pack_into('<I', data, table + blocks * 4, len(data))
    print(f'{len(codes)} codepoints, {blocks} blocks, {len(data)} bytes')
    return data


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--font', type=Path, required=True)
    parser.add_argument('--out', type=Path, default=ROOT / 'main/assets/deck_font.bin')
    args = parser.parse_args()
    args.out.write_bytes(bake(args.font))
