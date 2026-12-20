from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest
from zipfile import ZipFile

import yaml

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools'))
import build_macropad_yaml_docs as docs


class OfflineYamlDocs(unittest.TestCase):
    def test_pack_is_in_sync(self):
        check = subprocess.run([sys.executable, docs.__file__, '--check'], capture_output=True)
        self.assertEqual(check.returncode, 0, check.stderr)
        source = docs.GUIDE.read_text(encoding='utf-8')
        template = (docs.PACK / 'examples/template/macropad.yaml').read_text(encoding='utf-8')
        self.assertEqual(re.findall(r'^```yaml\n(.*?)^```$', source, re.M | re.S), [template])

    def test_unpacked_card_is_self_contained(self):
        with tempfile.TemporaryDirectory() as tmp:
            card = Path(tmp) / 'card'
            card.mkdir()
            active = card / 'macropad.yaml'
            active.write_bytes(b'existing keymap')
            archive = Path(tmp) / 'docs.zip'
            docs.write_zip(archive, docs.bundle_files())
            with ZipFile(archive) as z:
                members = {p.relative_to(docs.PACK.parent).as_posix()
                           for p in docs.PACK.rglob('*') if p.is_file()}
                self.assertEqual(set(z.namelist()), members)
                z.extractall(card)
            self.assertEqual(active.read_bytes(), b'existing keymap')
            pack = (card / docs.PACK.name).resolve()
            for page in pack.rglob('*.md'):
                for href in re.findall(r'\]\(([^)\n]+)\)', page.read_text(encoding='utf-8')):
                    link = href.partition('#')[0]
                    if link:
                        target = (page.parent / link).resolve()
                        self.assertTrue(target.is_relative_to(pack) and target.is_file(), (page.name, href))
            defaults = yaml.safe_load((pack / 'reference/default_macropad.yaml').read_bytes())
            builtins = {p['id'] for p in defaults['pages']}
            for path in (pack / 'examples').glob('*/macropad.yaml'):
                config = yaml.safe_load(path.read_bytes())
                ids = builtins | {p['id'] for p in config['pages']}
                self.assertIn(config['start_page'], ids)
                if 'navigation' in config:
                    nav = config['navigation']
                    self.assertTrue(1 <= nav['grid']['rows'] <= 6 and 1 <= nav['grid']['cols'] <= 8)
                    targets = nav.get('pages', ids)
                    self.assertTrue(targets and len(targets) == len(set(targets)) and set(targets) <= ids)
                for p in config['pages']:
                    icon = p.get('icon', {})
                    if icon.get('mode') == 'image':
                        self.assertTrue(icon['path'].startswith('/sdcard/'))
                        asset = (path.parent / icon['path'].removeprefix('/sdcard/')).resolve()
                        self.assertTrue(asset.is_relative_to(path.parent) and asset.is_file(), asset)
                    for k in p['keys']:
                        if 'goto' in k['action']:
                            self.assertIn(k['action']['goto'], ids)
            template = yaml.safe_load((pack / 'examples/template/macropad.yaml').read_bytes())['pages']
            self.assertEqual({kind for p in template for k in p['keys'] for kind in k['action']},
                             {'tap', 'hold', 'sequence', 'consumer', 'goto'})
            sequences = {k['label']: k['action']['sequence'] for p in template for k in p['keys']
                         if 'sequence' in k['action']}
            self.assertEqual(sequences['Shift+Space'], [{'down': 'LEFT_SHIFT'}, {'down': 'SPACE'},
                                                        {'up': 'SPACE'}, {'up': 'LEFT_SHIFT'}])
            self.assertEqual(sequences['Vim gg'], [{'down': 'G'}, {'up': 'G'}] * 2)
            self.assertEqual({p['icon']['mode'] for p in template}, {'ascii', 'image'})
            self.assertEqual([k['at'] for k in template[0]['keys'] if k.get('highlight') is True],
                             [[0, 0], [1, 1]])


if __name__ == '__main__':
    unittest.main()
