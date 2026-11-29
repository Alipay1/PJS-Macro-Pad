"""Install the desktop shortcut pack onto an identified PJS Macro Pad card.

By default locate the board's USB FAT volume by VID/PID and serial. --root is
for manually mounted cards/staging. Never replace a user's page or icon.
Requires PyYAML; bundled icons work offline. Local icon exports are optional.
"""
import argparse
from copy import deepcopy
import hashlib
import os
from pathlib import Path
import secrets
import subprocess
import sys

import yaml

PROJECT = Path(__file__).resolve().parents[1]
PACK = PROJECT / 'examples/software-deck'
ICON_DIR = 'macropad-apps'
BUILTIN_IDS = {'edit', 'tools', 'media', 'web', 'slides'}

MODIFIERS = {f'{side}_{key}' for side in ('LEFT', 'RIGHT') for key in ('CTRL', 'SHIFT', 'ALT', 'GUI')}

# Published pre-audit values, not a list of aliases. Upgrade only if the
# *entire* existing page matches that release (including all other buttons).
PRE_AUDIT_FIELDS = {
    'ad-route': {(0, 3): {'label': '选择孔径'}},
    'sc-view': {(1, 3): {'label': '下一视图'}, (1, 4): {'label': '上一视图'}},
    'xl-nav': {(0, 3): {'label': '跳至表头'}},
    'xl-data': {(0, 4): {'action': {'tap': ['F9']}}},
    'vim-mode': {(0, 3): {'action': {'tap': ['LEFT_SHIFT', 'I']}},
                 (1, 4): {'action': {'tap': ['LEFT_CTRL', 'V']}}},
}


def check_buttons(pages):
    missing = BUILTIN_IDS - {p['id'] for p in pages}
    if sum(len(p.get('keys', [])) for p in pages) + 10 * len(missing) > 512:
        raise ValueError('combined layout exceeds the firmware limit of 512 buttons')


def yaml_fields(node):
    return {key.value: value for key, value in node.value}


def canonical_page(page):
    # Compare equivalent v1 bindings, but never rewrite the original. Only
    # collapse the precise four edges emitted by a one-modifier tap chord.
    def usage(k): return 'SPACEBAR' if k == 'SPACE' else str(k)
    keys = []
    for key in page['keys']:
        action = key['action']
        if set(action) == {'sequence'}:
            steps = [{e: usage(k) for e, k in step.items()} for step in action['sequence']]
            action = {'sequence': steps}
            if len(steps) == 4 and [list(s) for s in steps] == [['down'], ['down'], ['up'], ['up']]:
                mod, keycode = steps[0]['down'], steps[1]['down']
                if mod in MODIFIERS and keycode not in MODIFIERS and [s['up'] for s in steps[2:]] == [keycode, mod]:
                    action = {'tap': [mod, keycode]}
        for kind in ('tap', 'hold'):
            if set(action) == {kind}:
                chord = [usage(k) for k in action[kind]]
                action = {kind: sorted(k for k in chord if k in MODIFIERS) +
                                [k for k in chord if k not in MODIFIERS]}
        keys.append({**key, 'action': action})
    return {**page, 'keys': keys}


def merge(original, pack_bytes):
    if len(pack_bytes) > 65536 or (original is not None and len(original) > 65536):
        raise ValueError('YAML exceeds 64 KiB')
    pack = yaml.safe_load(pack_bytes)
    if original is None:
        check_buttons(pack['pages'])
        return pack_bytes, len(pack['pages'])
    # Splice only newly added pages and changed values from a known release.
    # Do not dump the whole document: comments, BOM, line endings and custom
    # pages (including those before/after a changed page) belong to the user.
    src = original.decode('utf-8-sig')
    doc = yaml.safe_load(src)
    if not isinstance(doc, dict) or doc.get('version') != 1 or not isinstance(doc.get('pages'), list):
        raise ValueError('existing macropad.yaml is not a version-1 page table')
    pages = {p['id']: p for p in doc['pages']}
    additions = []
    if len(pages) != len(doc['pages']):
        raise ValueError('duplicate page IDs in existing YAML')
    master = pack_bytes.decode('utf-8').splitlines(keepends=True)
    nodes = dict((k.value, v) for k, v in yaml.compose(pack_bytes).value)['pages'].value
    seq = yaml_fields(yaml.compose(src))['pages']
    existing_nodes = dict(zip(pages, seq.value))
    result_doc = deepcopy(doc)
    expected_pages = {p['id']: p for p in result_doc['pages']}
    edits = []
    for page, node in zip(pack['pages'], nodes):
        pid = page['id']
        if pid not in pages:
            additions.append((page, node))
            continue
        existing = canonical_page(pages[pid])
        if existing == canonical_page(page): continue
        changes = PRE_AUDIT_FIELDS.get(pid, {})
        legacy = deepcopy(page)
        for key in legacy['keys']:
            key.update(changes.get(tuple(key['at']), {}))
        if not changes or existing != canonical_page(legacy):
            raise ValueError(f"page ID collision: {pid} (not overwriting a custom page)")
        old_keys = yaml_fields(existing_nodes[pid])['keys'].value
        for key, out_key, key_node in zip(page['keys'], expected_pages[pid]['keys'], old_keys):
            for name in changes.get(tuple(key['at']), {}):
                old = yaml_fields(key_node)[name]
                start, end = old.start_mark.index, old.end_mark.index
                value = key[name]
                out_key[name] = value
                if isinstance(value, str):
                    text = yaml.safe_dump(value, allow_unicode=True, default_style='"').strip()
                else:
                    text = yaml.safe_dump(value, default_flow_style=True, sort_keys=False, width=10000).strip()
                # Preserve surrounding layout. Comments *inside* a replaced
                # mapping cannot be assigned to the new steps unambiguously.
                if '#' in src[start:end]:
                    raise ValueError(f'cannot safely migrate annotated {pid} {key["at"]}; edit that key manually')
                end = start + len(src[start:end].rstrip())
                edits.append((start, end, text))
    combined = doc['pages'] + [p for p, _ in additions]
    check_buttons(combined)
    if not additions and not edits:
        return original, 0
    if additions and (seq.flow_style or not seq.value):
        raise ValueError('use a non-empty block-style pages list; no files changed')
    # Use the original sequence indentation, preserving CRLF if present.
    nl = '\r\n' if '\r\n' in src else '\n'
    blocks = []
    for _, node in additions:
        start = node.start_mark.line
        end = next((i for i in range(start+1, len(master)) if master[i].startswith('  - id:')), len(master))
        blocks.extend(' '*seq.start_mark.column + line.rstrip('\r\n')[2:] for line in master[start:end] if line.strip())
    pos = seq.end_mark.index
    if seq.end_mark.column and src[pos-seq.end_mark.column:pos].isspace():
        pos -= seq.end_mark.column
    if additions:
        edits.append((pos, pos, ('' if src[:pos].endswith('\n') else nl) + nl.join(blocks) + nl))
        result_doc['pages'].extend(p for p, _ in additions)
    merged = src
    for start, end, text in sorted(edits, reverse=True):
        merged = merged[:start] + text + merged[end:]
    if yaml.safe_load(merged) != result_doc:
        raise ValueError('could not preserve the existing YAML structure; no files changed')
    data = (b'\xef\xbb\xbf' if original.startswith(b'\xef\xbb\xbf') else b'') + merged.encode('utf-8')
    if len(data) > 65536:
        raise ValueError('merged YAML exceeds 64 KiB')
    return data, len(additions)


def publish(path, data):
    tmp = path.with_name(f'.mp-install-{secrets.token_hex(6)}.tmp')
    try:
        with tmp.open('xb') as f:
            f.write(data); f.flush(); os.fsync(f.fileno())
        if tmp.read_bytes() != data:
            raise OSError(f'write verification failed: {tmp}')
        os.replace(tmp, path)
        if path.read_bytes() != data:
            raise OSError(f'readback mismatch: {path}')
    finally:
        tmp.unlink(missing_ok=True)


def install(root, pack_dir=PACK, backups=PROJECT/'captures/card-backups'):
    root = root.resolve(strict=True)
    cfg = root/'macropad.yaml'
    original = cfg.read_bytes() if cfg.exists() else None
    pack = (pack_dir/'macropad.yaml').read_bytes()
    result,added = merge(original, pack)
    names = {p['icon']['path'] for p in yaml.safe_load(pack)['pages']}
    assets = {}
    for path in sorted(names):
        name = Path(path).name
        if path != f'/sdcard/{ICON_DIR}/{name}': raise ValueError(f'invalid pack icon path: {path}')
        local = pack_dir/ICON_DIR/name
        fallback = pack_dir/'fallback-icons'/name
        dest = root/ICON_DIR/name
        # Prefer an installed application's original art, then the bundled
        # pictogram. A card already using either known file keeps its bytes.
        choices = [p.read_bytes() for p in (local, fallback) if p.is_file()]
        if not choices: raise ValueError(f'missing SD icon: {name}')
        if not all(b.startswith(b'\x89PNG\r\n\x1a\n') for b in choices): raise ValueError(f'not PNG: {name}')
        if dest.exists() and dest.read_bytes() not in choices: raise ValueError(f'icon collision: {dest}')
        assets[dest] = choices[0]
    if original is not None and result != original:
        backups.mkdir(parents=True, exist_ok=True)
        backup = backups / (hashlib.sha256(original).hexdigest()+'.yaml')
        if not backup.exists(): publish(backup, original)
        if backup.read_bytes()!=original: raise ValueError(f'backup mismatch: {backup}')
        print('Original YAML backup:', backup)
    (root/ICON_DIR).mkdir(exist_ok=True)
    for path, data in assets.items():
        if not path.exists(): publish(path, data)
    if result != original:
        if (cfg.read_bytes() if cfg.exists() else None) != original: raise ValueError('card config changed during install')
        publish(cfg, result)
    print(f'{root}: {added} pages added, {len(assets)} verified icons, YAML SHA-256 {hashlib.sha256(result).hexdigest()}')


if __name__ == '__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, help='explicit card/staging directory instead of USB auto-detection')
    args=parser.parse_args()
    try:
        root=args.root
        if root is None:
            from reader_smoke import volume
            root=volume()
            if root is None: raise ValueError('no PJS Macro Pad FAT volume; enable reader mode first')
        install(root)
    except (OSError, KeyError, TypeError, ValueError, subprocess.SubprocessError, yaml.YAMLError) as e:
        sys.exit(f'Install stopped: {e}')
