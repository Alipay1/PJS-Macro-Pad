import base64
import struct
import sys
import unittest
import zlib
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools'))
from dump_screen import receive, encode_png


def frame():
    red_green = struct.pack('<2H',0xf800,0x07e0)
    blue = struct.pack('<H',0x001f)
    raw = red_green + blue*2
    return [b'boot\r\n',b'MPD1 old ERR busy\n', b'MPD1 aa BEGIN 2 2 90\r\n',
            b'MPD1 aa P 0 '+base64.b64encode(red_green),
            b'MPD1 aa R 1 '+base64.b64encode(b'\x02\0'+blue),
            b'MPD1 aa END %08x' % zlib.crc32(raw)], raw

class Capture(unittest.TestCase):
    def test_packet(self):
        lines, raw=frame()
        self.assertEqual(receive(iter(lines).__next__,b'aa',1),(2,2,90,raw))

    def test_reject_bad_frames(self):
        for index, value in ((3,b'MPD1 aa P 1 AAAA'),(4,b'MPD1 aa R 1 AQ=='),
                            (4,b'MPD1 aa R 1 AwAAAA=='),(-1,b'MPD1 aa END 00000000'),(2,b'MPD1 aa ERR BUSY')):
            lines,_=frame(); lines[index]=value
            with self.subTest(index=index,value=value), self.assertRaises((ValueError,struct.error)):
                receive(iter(lines).__next__,b'aa',1)

    def test_compressed_blocks(self):
        lines,raw=frame(); packed=zlib.compress(raw)
        make=lambda n,chunk: b'MPD1 aa Z %d ' % n + base64.b64encode(chunk)
        parts=[make(0,packed[:5]),make(1,packed[5:])]
        self.assertEqual(receive(iter([lines[2],*parts,lines[-1]]).__next__,b'aa',1)[3],raw)
        for broken in ([parts[1]], [make(0,packed[:-3])], [make(0,zlib.compress(raw*20))]):
            with self.assertRaises(ValueError):
                receive(iter([lines[2],*broken,lines[-1]]).__next__,b'aa',1)

    def test_upright_png(self):
        # Non-square physical frame; unique primary colours in each corner.
        p=(0xf800,0x07e0,0x001f,0xffff,0,0xffe0)
        raw=struct.pack('<6H',*p)
        for angle,wh,top_left in [(0,(2,3),b'\xff\0\0'),(90,(3,2),b'\0\0\0'),
                                  (180,(2,3),b'\xff\xff\0'),(270,(3,2),b'\0\xff\0')]:
            png=encode_png(2,3,angle,raw); self.assertEqual(struct.unpack('>II',png[16:24]),wh)
            size=struct.unpack('>I',png[33:37])[0]; scan=zlib.decompress(png[41:41+size]); self.assertEqual(scan[1:4],top_left)
            self.assertEqual(len(scan),(wh[0]*3+1)*wh[1]); self.assertIn(b'IEND',png)

if __name__ == '__main__': unittest.main()
