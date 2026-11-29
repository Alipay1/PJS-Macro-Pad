import hashlib
from collections import Counter
import shutil
import struct
from pathlib import Path
import sys
import tempfile
import unittest

import yaml

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT/'tools'))
from install_software_deck import merge, install, PACK


class SoftwarePack(unittest.TestCase):
    def setUp(self):
        self.pack = (PACK/'macropad.yaml').read_bytes()
        self.old = b'# keep my comment\r\nversion: 1\r\npages:\r\n  - id: mine\r\n    grid: {rows: 1, cols: 1}\r\n    keys: []\r\nstart_page: mine\r\ndisplay: {rotation: 270, brightness: 43}\r\n'

    def test_pages_and_geometry(self):
        pages = yaml.safe_load(self.pack)['pages']
        self.assertEqual(len({p['id'] for p in pages}), len(pages))
        self.assertEqual(len({p['title'] for p in pages}), len(pages))
        self.assertEqual(sum(len(p['keys']) for p in pages), 375)
        self.assertEqual(Counter(Path(p['icon']['path']).stem for p in pages), {
            'altium': 3, 'solidcraft': 3, 'kicad': 3, 'word': 3, 'powerpoint': 2, 'excel': 3,
            'windows': 3, 'linux': 3, 'vim': 3, 'photoshop': 3, 'premiere': 3,
            'illusion': 2, 'illustrator': 2, 'amd': 1, 'nvidia': 1,
        })
        for p in pages:
            self.assertIn(' · ', p['title'])
            self.assertEqual(p['grid'], {'rows':2,'cols':5})
            slots = {tuple(k['at']) for k in p['keys']}
            self.assertEqual(len(slots), len(p['keys']))
            self.assertTrue(slots and slots <= {(r, c) for r in range(2) for c in range(5)})
            for k in p['keys']:
                if p['id'] == 'ad-route' and k['at'] == [0, 4]:
                    self.assertEqual(k['action'], {'sequence': [{'down':'LEFT_SHIFT'}, {'down':'SPACE'},
                                                                {'up':'SPACE'}, {'up':'LEFT_SHIFT'}]})
                elif p['id'] == 'vim-mode' and k['at'] == [0, 3]:
                    self.assertEqual(k['action'], {'sequence': [{'down':'G'}, {'up':'G'}, {'down':'LEFT_SHIFT'},
                                                                {'down':'I'}, {'up':'I'}, {'up':'LEFT_SHIFT'}]})
                else:
                    self.assertEqual(set(k['action']), {'tap'})

    def test_merge_retains_comments_settings_and_is_idempotent(self):
        original=b'\xef\xbb\xbf'+self.old
        result, added=merge(original,self.pack)
        self.assertTrue(result.startswith(b'\xef\xbb\xbf# keep my comment\r\n'))
        self.assertNotIn(b'\n',result.replace(b'\r\n',b''))
        self.assertEqual(added,38)
        doc=yaml.safe_load(result)
        self.assertEqual((doc['start_page'],doc['display'],doc['pages'][0]),('mine',{'rotation':270,'brightness':43},yaml.safe_load(original)['pages'][0]))
        self.assertEqual(merge(result,self.pack),(result,0))
        with self.assertRaisesRegex(ValueError,'collision'):
            merge(original.replace(b'id: mine', b'id: ad-sch'),self.pack)

    def test_upgrade_card_saved_by_firmware(self):
        legacy = self.pack.replace(b'\r\n', b'\n').split(b'  - id: win-system\n', 1)[0]
        explicit = b'sequence: [{down: LEFT_SHIFT}, {down: SPACE}, {up: SPACE}, {up: LEFT_SHIFT}]'
        self.assertIn(explicit, legacy)
        wrong = legacy.replace(b'{up: SPACE}, {up: LEFT_SHIFT}', b'{up: LEFT_SHIFT}, {up: SPACE}')
        with self.assertRaisesRegex(ValueError, 'collision'):
            merge(wrong, self.pack)
        # New firmware serializes SPACE as SPACEBAR in edge lists, too.
        self.assertEqual(merge(legacy.replace(b': SPACE}', b': SPACEBAR}'), self.pack)[1], 21)
        legacy = legacy.replace(explicit, b'tap: [LEFT_SHIFT, SPACE]')
        saved = legacy.replace(b'[SPACE]', b'[SPACEBAR]').replace(b', SPACE]', b', SPACEBAR]')
        upgraded, added = merge(saved, self.pack)
        self.assertEqual(added, 21)
        self.assertTrue(upgraded.startswith(saved))
        self.assertEqual(merge(upgraded, self.pack), (upgraded, 0))
        with self.assertRaisesRegex(ValueError, 'collision'):
            merge(saved.replace(b'[SPACEBAR]', b'[TAB]'), self.pack)

    def test_migrate_published_shortcuts_without_overwriting_customizations(self):
        canonical = self.pack.decode('utf8').replace('\r\n', '\n')
        replacements = [
            ('"过孔尺寸"', '"选择孔径"'), ('"上一标签"', '"上一视图"'), ('"下一标签"', '"下一视图"'),
            ('"工作表开头"', '"跳至表头"'), ('"重算全部", action: {tap: [LEFT_CTRL, LEFT_ALT, F9]}',
             '"重算全部", action: {tap: [F9]}'),
            ('{sequence: [{down: G}, {up: G}, {down: LEFT_SHIFT}, {down: I}, {up: I}, {up: LEFT_SHIFT}]}',
             '{tap: [LEFT_SHIFT, I]}'), ('"矩形选择", action: {tap: [LEFT_CTRL, Q]}', '"矩形选择", action: {tap: [LEFT_CTRL, V]}'),
        ]
        old = canonical
        for new, previous in replacements:
            self.assertIn(new, old)
            old = old.replace(new, previous, 1)
        old = old.replace('"矩形选择",', '"矩形选择", ', 1).replace('    title: "Vim · 模式与插入"',
                    '    # my page note\n    title: "Vim · 模式与插入"').replace('rotation: 90, brightness: 100', 'rotation: 270, brightness: 43')
        old = b'\xef\xbb\xbf' + old.replace('\n', '\r\n').encode()
        migrated, added = merge(old, self.pack)
        self.assertEqual(added, 0)
        self.assertEqual(yaml.safe_load(migrated)['pages'], yaml.safe_load(canonical)['pages'])
        self.assertIn(b'    # my page note\r\n', migrated)
        self.assertTrue(migrated.startswith(b'\xef\xbb\xbf'))
        self.assertNotIn(b'\n', migrated.replace(b'\r\n', b''))
        self.assertIn(b'rotation: 270, brightness: 43', migrated)
        self.assertEqual(merge(migrated, self.pack), (migrated, 0))
        # Old publisher's card missing the 21 additional pages: migrate and append in one splice.
        partial = old.split(b'  - id: win-system\r\n', 1)[0]
        upgraded, added = merge(partial, self.pack)
        self.assertEqual(added, 21)
        self.assertEqual(yaml.safe_load(upgraded)['pages'], yaml.safe_load(canonical)['pages'])
        altered = old.replace('"矩形选择"'.encode(), '"我的选择"'.encode(), 1)
        with self.assertRaisesRegex(ValueError, 'page ID collision: vim-mode'):
            merge(altered, self.pack)

    def test_page_count_is_not_a_resource_budget(self):
        data = b'version: 1\nstart_page: p299\npages:\n' + b''.join(
            f'  - id: p{i}\n    grid: {{rows: 1, cols: 1}}\n    keys: []\n'.encode() for i in range(300))
        result, added = merge(data, self.pack)
        self.assertEqual(added, 38)
        self.assertEqual(yaml.safe_load(result)['start_page'], 'p299')
        with self.assertRaisesRegex(ValueError, '64 KiB'):
            merge(data + b'#' * 50000, self.pack)
        # The inherited 50 keys count, whether installing on a blank or an existing card.
        too_many = yaml.safe_dump({'pages': [{'id': 'bulk', 'keys': [None]*463}]}).encode()
        with self.assertRaisesRegex(ValueError, '512 buttons'):
            merge(None, too_many)

    def test_clean_checkout_installs_all_actual_icons_offline(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)/'card'; root.mkdir()
            # Simulate a checkout without the six ignored local exe exports.
            pack = Path(tmp)/'pack'
            private = {p.name for p in (PACK/'fallback-icons').glob('*.png')}
            shutil.copytree(PACK, pack, ignore=lambda dirname, _: private if Path(dirname).name == 'macropad-apps' else set())
            install(root, pack)
            installed = {p.name for p in (root/'macropad-apps').glob('*.png')}
            self.assertEqual(installed, {Path(p['icon']['path']).name for p in yaml.safe_load(self.pack)['pages']})
            for name in installed:
                png = (root/'macropad-apps'/name).read_bytes()
                self.assertEqual((png[:8], struct.unpack('>II',png[16:24])), (b'\x89PNG\r\n\x1a\n', (64,64)))
            # Installing later from a PC with local exports must leave the known fallback as-is.
            dest = root/'macropad-apps/word.png'; fallback = dest.read_bytes()
            (pack/'macropad-apps/word.png').write_bytes((pack/'macropad-apps/windows.png').read_bytes())
            install(root, pack)
            self.assertEqual(dest.read_bytes(), fallback)

    def test_backup_and_collision_never_overwrite_card(self):
        with tempfile.TemporaryDirectory() as tmp:
            base=Path(tmp); root=base/'card'; root.mkdir(); icons=base/'pack'/'macropad-apps';icons.mkdir(parents=True)
            (icons.parent/'macropad.yaml').write_bytes(self.pack)
            for p in yaml.safe_load(self.pack)['pages']:
                (icons/Path(p['icon']['path']).name).write_bytes(b'\x89PNG\r\n\x1a\nfixture')
            cfg=root/'macropad.yaml'; cfg.write_bytes(self.old); install(root,icons.parent,base/'backups')
            self.assertEqual((base/'backups'/(hashlib.sha256(self.old).hexdigest()+'.yaml')).read_bytes(), self.old)
            saved=cfg.read_bytes(); dest=root/'macropad-apps/word.png'; dest.write_bytes(b'custom')
            with self.assertRaisesRegex(ValueError,'icon collision'):install(root,icons.parent,base/'backups')
            self.assertEqual(cfg.read_bytes(),saved);self.assertEqual(dest.read_bytes(),b'custom')
