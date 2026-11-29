"""Refresh the copy-ready, offline PJS Macro Pad YAML documentation from its sources."""
import argparse
from pathlib import Path
import posixpath
import re
import sys
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

ROOT = Path(__file__).resolve().parents[1]
PACK = ROOT / 'docs/macropad-yaml'
GUIDE = PACK / 'macropad-yaml-guide.md'
COPIES = {
    'navigation-profiles-guide.md': 'docs/macropad-yaml/navigation-profiles-guide.md',
    'reference/default_macropad.yaml': 'main/default_macropad.yaml',
    'examples/custom-deck/macropad.yaml': 'examples/custom-deck/macropad.yaml',
    'examples/custom-deck/icons/design.png': 'examples/custom-deck/icons/design.png',
    'examples/template/icons/design.png': 'examples/custom-deck/icons/design.png',
    'images/custom-ascii.png': 'docs/images/config/custom-ascii.png',
    'images/custom-image.png': 'docs/images/config/custom-image.png',
}
LINK = re.compile(r'\]\(([^)\n]+)\)')
ENTRY = re.compile(r'\{\s*"([A-Z0-9_]+)"\s*,\s*(0[xX][0-9a-fA-F]+)\s*\}')


def read_asset(path):
    # Git may check text out with CRLF; portable outputs use UTF-8 and LF.
    if path.suffix in {'.md', '.yaml'}:
        return path.read_text(encoding='utf-8').encode('utf-8')
    return path.read_bytes()


def usage_names(source, array):
    match = re.search(rf'\b{array}\s*\[\s*\]\s*=\s*\{{(.*?)\}}\s*;', source, re.S)
    if not match or not ENTRY.search(match[1]) or ENTRY.sub('', match[1]).strip(', \t\r\n'):
        raise ValueError(f'Cannot read the complete {array} table in mp_keynames.c')
    names = {}
    for name, code in ENTRY.findall(match[1]):
        names.setdefault(int(code, 16), []).append(name)
    return names


def key_reference():
    source = (ROOT / 'components/macropad_config/mp_keynames.c').read_text(encoding='utf-8')
    source = re.sub(r'/\*.*?\*/|//[^\n]*', '', source, flags=re.S)
    keyboard = usage_names(source, 'kbd_names')
    media = usage_names(source, 'consumer_names')
    lines = ['# PJS Macro Pad 键名表', '', '键名不区分大小写。同一行的名称代表同一个键。', '',
             '普通键和修饰键用于 `tap`、`hold` 以及 `sequence` 的 `down` / `up`。键盘键也可按用法码填写，例如 `kbd:0x29` 表示 `ESCAPE`。媒体键用于 `consumer`，填写名称，如 `MUTE`。']
    for title, names, width in (
        ('修饰键', {c: v for c, v in keyboard.items() if 0xE0 <= c <= 0xE7}, 2),
        ('媒体键', media, 4),
        ('普通键', {c: v for c, v in keyboard.items() if not 0xE0 <= c <= 0xE7}, 2),
    ):
        lines += ['', f'## {title}', '', '| HID 用法码 | YAML 键名 |', '| --- | --- |']
        for code, aliases in sorted(names.items()):
            spellings = '、'.join(f'`{name}`' for name in aliases)
            lines.append(f'| `0x{code:0{width}X}` | {spellings} |')
    return ('\n'.join(lines) + '\n').encode('utf-8')


def bundle_files():
    guide = GUIDE.read_text(encoding='utf-8')
    blocks = re.findall(r'^```yaml\n(.*?)^```$', guide, flags=re.M | re.S)
    if len(blocks) != 1:
        raise ValueError('The guide must contain one complete YAML template')
    files = {name: read_asset(ROOT / source) for name, source in COPIES.items()}
    files.update({
        'README.md': read_asset(PACK / 'README.md'),
        GUIDE.name: guide.encode('utf-8'),
        'examples/template/macropad.yaml': blocks[0].encode('utf-8'),
        'reference/keynames.md': key_reference(),
    })
    for name, data in files.items():
        if name.endswith('.md'):
            for target in LINK.findall(data.decode('utf-8')):
                path = target.partition('#')[0]
                if path and posixpath.normpath(posixpath.join(posixpath.dirname(name), path)) not in files:
                    raise ValueError(f'{name}: link not in the offline package: {target}')
    return files


def write_zip(path, files):
    path.parent.mkdir(parents=True, exist_ok=True)
    with ZipFile(path, 'w') as archive:
        for name, data in sorted(files.items()):
            # A single top-level directory and stable timestamps for distribution.
            archive.writestr(ZipInfo(f'{PACK.name}/{name}'), data, compress_type=ZIP_DEFLATED)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--check', action='store_true', help='verify the existing package without writing')
    mode.add_argument('--zip', action='store_true', help='also write build/macropad-yaml.zip')
    args = parser.parse_args()
    files = bundle_files()
    stale = []
    for name, data in files.items():
        path = PACK / name
        if path.is_file() and read_asset(path) == data:
            continue
        if args.check:
            stale.append(name)
        else:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
    if stale:
        print('Missing or out of date: ' + ', '.join(stale), file=sys.stderr)
        return 1
    print(f'{PACK}: {len(files)} files, offline links OK')
    if args.zip:
        path = ROOT / 'build' / (PACK.name + '.zip')
        write_zip(path, files)
        print(path)
    return 0


if __name__ == '__main__':
    sys.exit(main())
