import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools'))
from board_hil import RESOURCES, exchange, suite


class Wire:
    def __init__(self, data):
        self.data = bytearray(data)
        self.sent = []

    @property
    def in_waiting(self):
        return min(3, len(self.data))  # Split protocol tokens across reads.

    def write(self, data):
        self.sent.append(data)

    def read(self, n):
        value = self.data[:n]
        del self.data[:n]
        return value


class BoardProtocol(unittest.TestCase):
    def test_fragments_noise_and_stale_ticket(self):
        wire = Wire(b'log\nMPB1 00000002 ESP_OK 1 1\nMPB1 00000001 ESP_OK -1 42\r\n')
        self.assertEqual(exchange(wire, 'STATE touch', 1, '00000001'), ('ESP_OK', -1, 42))
        self.assertEqual(wire.sent, [b'\nMPB1 00000001 STATE touch\n'])

    def test_resource_with_underscore(self):
        wire = Wire(b'MPB1 00000001 ESP_OK 1 0\n')
        self.assertEqual(exchange(wire, 'STATE card_detect', 1, '00000001'), ('ESP_OK', 1, 0))

    def test_no_retry_of_mutation(self):
        wire = Wire(b'MPB1 00000001 ESP_OK 1 0 extra\n')
        with self.assertRaises(TimeoutError):
            exchange(wire, 'CLICK', .01, '00000001')
        self.assertEqual(len(wire.sent), 1)

    def test_no_multiline_or_zero_ticket(self):
        wire = Wire(b'')
        for cmd, ticket in [('CLICK\nMIC', '00000001'), ('CLICK', '00000000')]:
            with self.assertRaises(ValueError):
                exchange(wire, cmd, 1, ticket)
        self.assertFalse(wire.sent)

    def test_suite_checks_observed_values(self):
        checks = dict(suite())
        for name, value, detail in [('STATE touch', 10752, 0), ('BUTTON 1', 0, 1),
                                    ('MIC', 0, 0), ('STATE sd_power', 0, 1)]:
            with self.subTest(name=name):
                self.assertFalse(checks[name](('ESP_OK', value, detail)))
        self.assertEqual(sum(s.startswith('STATE ') for s in checks), len(RESOURCES) - 1)
        self.assertNotIn('CAMERA', checks)
        self.assertIn('CAMERA', dict(suite(include_camera=True)))
