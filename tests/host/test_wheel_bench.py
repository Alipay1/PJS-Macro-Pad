import sys
import unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools'))
from wheel_bench import stats, collect

class Port:
    def __init__(self): self.command = None
    def write(self, data): self.command = data

class WheelTrace(unittest.TestCase):
    def test_decode_and_separate_idle_release(self):
        lines = [b'normal IDF log\r\n']
        # Drag: 15 ms between submissions. Neither idle frames nor the
        # deliberately slow page-change tick can improve the measured rate.
        for i in range(49):
            presented = i * 15000 if 2 <= i <= 18 else 0
            tick = 210000 if i == 19 else 11000
            lines.append(f'MPW1 F {i} 15000 {tick} 2000 1000 2000 1000 8192 {presented}\n'.encode())
        port = Port()
        result = collect(port, iter(lines + [b'MPW1 END 2\n']))
        self.assertEqual(port.command,b'\nMPWHEEL\n')
        self.assertEqual(result['end_page'],2)
        self.assertEqual(result['summary']['drag_fps'],66.67)
        self.assertEqual(result['summary']['release_tick_ms'],210)
        self.assertEqual(result['summary']['p95_ms'],15)
        self.assertEqual(result['summary']['other_tick_ms'],5)

    def test_invalid_or_interrupted_replay(self):
        for line in (b'MPW1 CANCEL\n', b'MPW1 BUSY\n', b'MPW1 END 1\n'):
            with self.subTest(line=line), self.assertRaises(ValueError):
                collect(Port(),iter([line]))
        with self.assertRaises(ValueError): stats([{'present_at':0}]*49)

if __name__ == '__main__': unittest.main()
