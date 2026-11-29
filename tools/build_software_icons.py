"""Rebuild the bundled 64px SD artwork from pinned upstream SVGs (CairoSVG).

Not used by the installer. Never replaces the six private application exports.
"""
from io import BytesIO
from pathlib import Path
from urllib.request import urlopen
from xml.etree import ElementTree as ET

import cairosvg
from PIL import Image

PACK = Path(__file__).resolve().parents[1] / 'examples/software-deck'
RAW = 'https://raw.githubusercontent.com/'
TABLER = RAW + 'tabler/tabler-icons/cade2ac67f6c09f96363f096410172ebd1cc9eb3/'  # v3.31.0
SIMPLE = RAW + 'simple-icons/simple-icons/43e5f038f228b3141d353d16a81ac6d6fbf231cf/'  # 15.0.0

# (SD basename, upstream outline, ink). Particle Illusion uses a particle
# pictogram rather than presenting a third-party drawing as the vendor's logo.
TABLER_ICONS = [
    ('windows', 'brand-windows', '#57B8FF'), ('photoshop', 'brand-adobe-photoshop', '#58BEFF'),
    ('premiere', 'brand-adobe-premier', '#B7A5FF'), ('illustrator', 'brand-adobe-illustrator', '#FFAB53'),
    ('illusion', 'sparkles', '#E79EDB'), ('amd', 'brand-amd', '#F98077'),
]
SIMPLE_ICONS = [('linux', 'gnome', '#88B8EB'), ('vim', 'vim', '#66C78B'), ('nvidia', 'nvidia', '#76B900')]
FALLBACKS = [
    ('altium', 'circuit-resistor', '#E0AC48'), ('solidcraft', 'cube', '#56C0B0'),
    ('kicad', 'circuit-capacitor', '#82B5FF'), ('word', 'file-text', '#76B2FF'),
    ('powerpoint', 'presentation', '#FFA879'), ('excel', 'table', '#6AD69C'),
]


def fetch(url):
    with urlopen(url, timeout=30) as response:
        return response.read()


def render(directory, entries, source, *, filled=False):
    directory.mkdir(parents=True, exist_ok=True)
    for name, slug, color in entries:
        svg = ET.fromstring(fetch(f'{source}/{slug}.svg'))
        svg.set('fill' if filled else 'stroke', color)
        # Keep a margin around the logo in the wheel; RGBA is transparent outside it.
        png = cairosvg.svg2png(bytestring=ET.tostring(svg), output_width=54, output_height=54)
        with Image.open(BytesIO(png)) as mark:
            tile = Image.new('RGBA', (64, 64))
            tile.paste(mark.convert('RGBA'), (5, 5))
            tile.save(directory / f'{name}.png')


if __name__ == '__main__':
    source = TABLER + 'icons/outline'
    render(PACK / 'macropad-apps', TABLER_ICONS, source)
    render(PACK / 'macropad-apps', SIMPLE_ICONS, SIMPLE + 'icons', filled=True)
    render(PACK / 'fallback-icons', FALLBACKS, source)
    licenses = PACK / 'icon-licenses'
    licenses.mkdir(exist_ok=True)
    for name, url in [('Tabler-MIT.txt', TABLER + 'LICENSE'), ('Simple-Icons-CC0.txt', SIMPLE + 'LICENSE.md')]:
        (licenses / name).write_bytes(fetch(url))
