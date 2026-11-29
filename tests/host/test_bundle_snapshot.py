"""Metadata and assembler input must come from the same validated PKB read."""
import json
from pathlib import Path
import re
import shutil
import sys
import tempfile
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[2]
TOOLS = ROOT / 'components/pocketjs/pocket_runtime/tools'
sys.path.insert(0, str(TOOLS))
try:
    import embed_bundle
finally:
    sys.path.pop(0)


class TestBundleSnapshot(unittest.TestCase):
    def test_ui_and_hid_product_names_match(self):
        product = json.loads((ROOT / 'ui/product.json').read_text(encoding='utf-8'))
        hid_header = (ROOT / 'components/macropad_hid/include/mp_hid.h').read_text(encoding='utf-8')
        self.assertIn(f'#define MP_HID_PRODUCT_NAME "{product["name"]}"', hid_header.splitlines())

    def test_rebuilt_bundle_matches_native_profile(self):
        for variant in ('landscape', 'portrait'):
            with self.subTest(variant=variant):
                export = ROOT / f'ui/dist/{variant}-profile'
                declared = json.loads((ROOT / f'ui/pocket.host.{variant}.json').read_text(encoding='utf-8'))
                exported = json.loads((export / 'pocket.host.json').read_text(encoding='utf-8'))
                self.assertEqual(exported['id'], declared['id'])
                native = (ROOT / f'main/profiles/{variant}/pocket_profile.h').read_text(encoding='utf-8')
                self.assertEqual(native, (export / 'pocket_profile.h').read_text(encoding='utf-8'))
                digest = re.search(r'&pocket_profile_facts_data,\s*\{([0-9, ]+)\}', native)
                self.assertIsNotNone(digest, 'missing hash in the generated C profile')
                _, bundle_hash = embed_bundle.host_contract((ROOT / f'ui/dist/macropad-{variant}.pkb').read_bytes())
                self.assertEqual(bytes(map(int, digest[1].split(','))), bundle_hash)

    def test_compile_does_not_reopen_mutable_ui_output(self):
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            for variant in ('landscape', 'portrait'):
                with self.subTest(variant=variant):
                    source = work / f'{variant}.pkb'
                    shutil.copyfile(ROOT / f'ui/dist/macropad-{variant}.pkb', source)
                    payload = source.read_bytes()
                    out = work / variant
                    embed_bundle.generate(source, ROOT / f'ui/dist/{variant}-profile/pocket.host.json', variant, out)
                    source.write_bytes(b'subsequent UI build')
                    stem = out / ('pocketjs_bundle_' + variant)
                    asm = stem.with_suffix('.S').read_text()
                    snapshot = stem.with_suffix('.pkb')
                    self.assertIn(f'.incbin "{embed_bundle.escaped(snapshot)}"', asm)
                    self.assertEqual(payload, snapshot.read_bytes())
                    self.assertIn(f'.size = {len(payload)}U', stem.with_suffix('.c').read_text())

    def test_deflated_snapshot_round_trips_both_host_profiles(self):
        with tempfile.TemporaryDirectory() as tmp:
            for variant in ('landscape', 'portrait'):
                with self.subTest(variant=variant):
                    source = ROOT / f'ui/dist/macropad-{variant}.pkb'
                    out = Path(tmp) / variant
                    embed_bundle.generate(source, ROOT / f'ui/dist/{variant}-profile/pocket.host.json',
                                          variant, out, deflate=True)
                    stem = out / ('pocketjs_bundle_' + variant)
                    snapshot = stem.with_suffix('.pkb.z')
                    packed, original = snapshot.read_bytes(), source.read_bytes()
                    self.assertEqual(zlib.decompress(packed), original)
                    self.assertLess(len(packed), len(original))
                    self.assertIn(f'.incbin "{embed_bundle.escaped(snapshot)}"', stem.with_suffix('.S').read_text())
                    descriptor = stem.with_suffix('.c').read_text()
                    self.assertIn(f'.size = {len(packed)}U', descriptor)
                    self.assertIn(f'.unpacked_size = {len(original)}U', descriptor)
