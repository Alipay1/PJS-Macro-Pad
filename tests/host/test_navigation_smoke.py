from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools'))
from navigation_smoke import State, probe


class Wire:
    def __init__(self): self.sent = []
    def write(self, request): self.sent.append(request)


class NavigationProbe(unittest.TestCase):
    def test_reads_state_without_repeating_a_touch(self):
        wire = Wire()
        lines = iter([b'IDF log\n', b'MPN1 END B pcb-view 300 0 1 44\n'])
        self.assertEqual(probe(wire, lines, 'B'), State('pcb-view', 300, False, True, 44))
        self.assertEqual(wire.sent, [b'\nMPNAV B\n'])

    def test_rejects_cancelled_wrong_and_malformed_responses(self):
        for response in [b'BUSY', b'CANCEL', b'END F edit 1 0 0 12', b'END B edit 1 3 0 12']:
            with self.subTest(response=response), self.assertRaises(ValueError):
                probe(Wire(), iter([b'MPN1 '+response+b'\n']), 'B')
