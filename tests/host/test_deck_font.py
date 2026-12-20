"""Validate the complete embedded deck font without needing the source TTF."""
from pathlib import Path
import struct
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[2]


class DeckFont(unittest.TestCase):
    def test_archive(self):
        data = (ROOT / 'main/assets/deck_font.bin').read_bytes()
        magic, count = struct.unpack_from('<4sI', data)
        self.assertEqual(magic, b'MPF1')
        self.assertEqual(count, 30890)
        codes = struct.unpack_from(f'<{count}I', data, 8)
        self.assertEqual(list(codes), sorted(set(codes)))
        self.assertTrue(set(map(ord, '言语激活龘龍㐀')).issubset(codes))
        self.assertGreater(codes[-1], 0xffff)

        blocks = (count + 31) // 32
        offsets = struct.unpack_from(f'<{blocks + 1}I', data, 8 + count * 4)
        self.assertEqual(offsets[0], 8 + 4 * (count + blocks + 1))
        self.assertEqual(offsets[-1], len(data))
        stride = 2 + 28 * 35 // 2
        blanks = []
        for i, (lo, hi) in enumerate(zip(offsets, offsets[1:])):
            cells = zlib.decompress(data[lo:hi])
            group = codes[i * 32:(i + 1) * 32]
            self.assertEqual(len(cells), len(group) * stride)
            for j, cp in enumerate(group):
                if not any(cells[j * stride + 2:(j + 1) * stride]):
                    blanks.append(cp)
        self.assertEqual(blanks, [0x20, 0xa0, 0x2002, 0x2003, 0x3000])
