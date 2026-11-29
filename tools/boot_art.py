#!/usr/bin/env python3
"""Bake the PocketJS mark and Noto Sans SC wordmark/status masks for the native boot screen."""
import argparse
from itertools import groupby
from pathlib import Path
import re

from fontTools.ttLib import TTFont
from PIL import Image, ImageDraw, ImageFont
import pymupdf

ROOT = Path(__file__).resolve().parents[1]
LABELS = {
    'LOCAL_CONFIG': '正在读取启动配置', 'WIRELESS': '正在准备无线服务', 'AUDIO': '正在启动音频',
    'CARD': '正在挂载 SD 卡', 'CONFIG': '正在加载键表', 'USB': '正在启动 USB',
    'TOUCH': '正在连接触摸', 'KEYBOARD': '正在打开键盘', 'ERROR': '键盘启动失败',
    'TOUCH_RETRY': '触摸重试中', 'CARD_RETRY': 'SD 卡重试中',
    'LEFT': '（', 'RIGHT': '）', 'SLASH': '/', **{f'DIGIT_{i}': str(i) for i in range(10)},
}
NOTICES = {'NO_TOUCH': '触摸未连接', 'NO_CARD': 'SD 卡未挂载'}
INK = (19, 19, 29)


def face(path, size, weight):
    font = ImageFont.truetype(str(path), size)
    font.set_variation_by_axes([weight])
    return font


def ink(text, font):
    left, top, right, bottom = font.getbbox(text, anchor='ls')
    im = Image.new('L', (right - left, bottom - top))
    ImageDraw.Draw(im).text((-left, -top), text, font=font, anchor='ls', fill=255)
    box = im.getbbox()
    return im.crop(box), top + box[1]


def wordmark(path, width, height):
    available = width - 2 * (width // 14)
    if width > height:
        # One 112 px line at its natural aspect ratio. Shrink only if it would overrun the margins.
        ss = 4
        bold, regular = face(path, 112 * ss, 780), face(path, 112 * ss, 540)
        pjs, py = ink('PJS', bold)
        name, ny = ink('Macro Pad', regular)
        space = round(regular.getlength(' '))
        top, bottom = min(py, ny), max(py + pjs.height, ny + name.height)
        scale = min(1 / ss, available / (pjs.width + space + name.width))
        for key, image, y, pad in [('WIDE_PJS', pjs, py, space), ('WIDE_NAME', name, ny, 0)]:
            row = Image.new('L', (image.width + pad, bottom - top))
            row.paste(image, (0, y - top))
            yield key, row.resize((round(row.width * scale), round(row.height * scale)), Image.Resampling.LANCZOS)
    else:
        h = height // 3
        pjs, _ = ink('PJS', face(path, 320, 780))
        name, _ = ink('Macro Pad', face(path, 320, 540))
        h2 = min(int(available * name.height / name.width), h // 3)
        h1 = min(int(available * pjs.height / pjs.width), h - h // 14 - h2)
        for key, image, target in [('TALL_PJS', pjs, h1), ('TALL_NAME', name, h2)]:
            yield key, image.resize((round(image.width * target / image.height), target), Image.Resampling.LANCZOS)


def label(text, font, size):
    # Keep a common baseline and the advance (including side bearings) for the retry counter.
    im = Image.new('L', (round(font.getlength(text)), 4 * (size + 8)))
    ImageDraw.Draw(im).text((0, 4 * (size + 1)), text, font=font, anchor='ls', fill=255)
    return im.resize((round(im.width / 4), size + 8), Image.Resampling.LANCZOS)


def encode(image):
    """Independent rows: high nibble = coverage, low nibble = run length minus one."""
    data = bytearray()
    pixels = image.tobytes()
    for y in range(image.height):
        row = pixels[y * image.width:(y + 1) * image.width]
        for alpha, run in groupby(row, key=lambda p: (p * 15 + 127) // 255):
            length = sum(1 for _ in run)
            while length:
                n = min(16, length)
                data.append(alpha << 4 | (n - 1))
                length -= n
    return data


def rgb565(rgb):
    r, g, b = rgb
    return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3


def mark():
    with pymupdf.open(ROOT / 'main/assets/pocketjs-mark.svg') as doc:
        page = doc[0]
        scale = 96 * 4 / page.rect.width
        pix = page.get_pixmap(matrix=pymupdf.Matrix(scale, scale), alpha=True)
        image = Image.frombytes('RGBa', (pix.width, pix.height), pix.samples).convert('RGBA')
    image = image.resize((96, 96), Image.Resampling.LANCZOS)
    image = image.crop(image.getchannel('A').getbbox())
    flat = Image.new('RGB', image.size, INK)
    flat.paste(image, mask=image.getchannel('A'))
    data = bytearray()
    for y in range(flat.height):
        row = (rgb565(flat.getpixel((x, y))) for x in range(flat.width))
        for color, pixels in groupby(row):
            data.extend((sum(1 for _ in pixels), color & 255, color >> 8))
    return flat.width, flat.height, data


def bake(path, out):
    with TTFont(path) as font:
        wanted = set('PJS Macro Pad' + ''.join([*LABELS.values(), *NOTICES.values()]))
        missing = wanted - set(map(chr, font.getBestCmap()))
        if missing:
            raise ValueError('missing glyphs: ' + ''.join(sorted(missing)))
    layout = (ROOT / 'components/macropad_config/include/mp_layout.h').read_text()
    w, h = (int(re.search(rf'#define MP_PANEL_{axis} (\d+)', layout)[1]) for axis in ('WIDTH', 'HEIGHT'))
    images = dict([*wordmark(path, h, w), *wordmark(path, w, h)])
    for labels, size, weight in [(LABELS, 26, 520), (NOTICES, 19, 480)]:
        font = face(path, size * 4, weight)
        images.update((key, label(text, font, size)) for key, text in labels.items())

    data, entries = bytearray(), []
    for key, image in images.items():
        entries.append(f'    [ART_{key}] = {{{len(data)}, {image.width}, {image.height}}},')
        data.extend(encode(image))
    mw, mh, logo = mark()
    logo_offset = len(data)
    data.extend(logo)
    header = '\n'.join([
        '/* Generated by tools/boot_art.py. See main/assets/NOTICE.md. */',
        '#pragma once', '#include <stdint.h>', '', 'enum {',
        *(f'    ART_{key},' for key in images), '};', '',
        'static const struct { uint32_t offset; uint16_t width, height; } boot_masks[] = {',
        *entries, '};', '',
        f'#define BOOT_INK 0x{rgb565(INK):04x}u',
        f'static const struct {{ uint32_t offset; uint16_t width, height; }} boot_mark = {{{logo_offset}, {mw}, {mh}}};', '',
    ])
    out.mkdir(parents=True, exist_ok=True)
    (out / 'boot_art.bin').write_bytes(data)
    (out / 'boot_art.h').write_text(header, encoding='utf-8', newline='\n')
    print(f'{len(images)} masks and {mw}x{mh} mark, {len(data)} bytes')


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--font', required=True, type=Path, help='NotoSansSC-VF.ttf (2.04)')
    cli.add_argument('--out', type=Path, default=ROOT / 'main/assets')
    opts = cli.parse_args()
    bake(opts.font, opts.out)
