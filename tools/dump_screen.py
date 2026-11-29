#!/usr/bin/env python3
"""Capture the PJS Macro Pad debug UART as an upright PNG (needs pyserial)."""
import argparse
import base64
import os
from pathlib import Path
import secrets
import struct
import tempfile
import time
import zlib


def receive(readline, token, timeout, resend=None):
    prefix = b'MPD1 ' + token + b' '
    deadline = time.monotonic() + timeout
    retry_at = time.monotonic() + 7
    pixels = bytearray()
    width = height = rotation = row = seq = 0
    inflater = None
    while time.monotonic() < deadline:
        if not width and resend is not None and time.monotonic() >= retry_at:
            resend()
            retry_at = time.monotonic() + 7
        line = readline()
        start = line.find(prefix)
        if start < 0:  # Normal IDF logs or an earlier request.
            continue
        fields = line[start + len(prefix):].split()
        if fields[:1] == [b'ERR']:
            raise ValueError('board: ' + b' '.join(fields[1:]).decode('ascii', 'replace'))
        if len(fields) == 4 and fields[0] == b'BEGIN':
            width, height, rotation = map(int, fields[1:])
            if not (0 < width <= 2048 and 0 < height <= 2048 and rotation in (0, 90, 180, 270)):
                raise ValueError('invalid framebuffer dimensions or rotation')
            pixels.clear()
            row = seq = 0
            inflater = None
        elif width and len(fields) == 3 and fields[0] == b'Z':
            if row or int(fields[1]) != seq:
                raise ValueError(f'missing or out-of-order compressed block {seq}')
            if inflater is None:
                inflater = zlib.decompressobj()
            budget = width * height * 2 - len(pixels)
            data = inflater.decompress(base64.b64decode(fields[2], validate=True), budget + 1)
            if len(data) > budget or inflater.unused_data:
                raise ValueError('compressed framebuffer exceeds announced size')
            pixels.extend(data)
            seq += 1
        elif width and len(fields) == 3 and fields[0] in (b'R', b'P'):
            if inflater is not None or int(fields[1]) != row or row >= height:
                raise ValueError(f'missing or out-of-order scanline {row}')
            data = base64.b64decode(fields[2], validate=True)
            if fields[0] == b'R':
                decoded = bytearray()
                for count, color in struct.iter_unpack('<H2s', data):
                    if not count or len(decoded) + 2 * count > 2 * width:
                        raise ValueError(f'invalid run on scanline {row}')
                    decoded.extend(color * count)
                data = decoded
            if len(data) != 2 * width:
                raise ValueError(f'invalid length on scanline {row}')
            pixels.extend(data)
            row += 1
        elif width and len(fields) == 2 and fields[0] == b'END':
            complete = (inflater.eof and len(pixels) == 2 * width * height) if inflater else row == height
            if not complete or int(fields[1], 16) != zlib.crc32(pixels):
                raise ValueError('incomplete frame or CRC mismatch')
            return width, height, rotation, pixels
    raise TimeoutError(f'no complete frame ({row} rows); close the serial monitor and check firmware/port')


def serial_lines(uart):
    """Read UART bursts (not one Windows syscall per byte); preserve partial lines."""
    buf = bytearray()
    while True:
        i = buf.find(b'\n')
        if i >= 0:
            line = bytes(buf[:i+1]); del buf[:i+1]
            yield line
            continue
        if len(buf) > 4096:
            buf.clear()  # a noisy or unrelated console line
        part = uart.read(min(4096, uart.in_waiting or 1))
        if part:
            buf.extend(part)
        else:
            yield b''  # let receive() check its overall deadline


def encode_png(w, h, angle, pixels):
    # Undo the panel transform in mp_layout_to_panel, not the touch transform.
    width, height = (h, w) if angle in (90, 270) else (w, h)
    origin, dx, dy = {0: (0, 1, w), 90: ((h-1)*w, -w, 1),
                      180: (w*h-1, -1, -w), 270: (w-1, w, -1)}[angle]
    image = bytearray()
    for y in range(height):
        pos = origin + y * dy
        image.append(0)  # PNG row filter: none
        for _ in range(width):
            color = pixels[2*pos] | (pixels[2*pos + 1] << 8)
            r, g, b = color >> 11, (color >> 5) & 63, color & 31
            image.extend(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)))
            pos += dx

    def chunk(kind, body):
        return struct.pack('>I', len(body)) + kind + body + struct.pack('>I', zlib.crc32(kind + body))
    hdr = struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)
    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', hdr) + chunk(b'IDAT', zlib.compress(image)) + chunk(b'IEND', b'')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-p', '--port', default=os.environ.get('MACROPAD_PORT'))
    parser.add_argument('-o', '--output', type=Path, default=Path(__file__).resolve().parents[1] / 'captures' / 'screen.png')
    parser.add_argument('--timeout', type=float, default=125, help='whole-frame deadline in seconds')
    parser.add_argument('--panel', action='store_true', help='keep physical panel orientation')
    view = parser.add_mutually_exclusive_group()
    view.add_argument('--page', type=int, metavar='N', help='switch to page N (1-based) before capture')
    view.add_argument('--settings', action='store_true', help='open settings before capture')
    args = parser.parse_args()
    if args.page is not None and args.page < 1:
        parser.error('--page must be positive')
    if args.timeout <= 0:
        parser.error('--timeout must be positive')
    try:
        import serial
        from serial.tools import list_ports
    except ImportError:
        parser.exit(1, 'Install pyserial: python -m pip install pyserial\n')
    port = args.port
    if not port:
        ports = [p.device for p in list_ports.comports() if p.vid == 0x1a86 and p.pid == 0x7523]
        if len(ports) != 1:
            parser.exit(1, 'Pass --port: expected exactly one CH340 debug adapter.\n')
        port = ports[0]
    try:
        with serial.Serial(port=None, baudrate=115200, timeout=0.25, write_timeout=2) as uart:
            uart.dtr = uart.rts = False  # Do not reset the board just to capture it.
            uart.port = port
            uart.open()
            time.sleep(0.1)  # allow the CH340 line state to settle when reopening
            uart.reset_input_buffer()
            token = secrets.token_hex(4).encode('ascii')
            option = b' S' if args.settings else b' P%d' % (args.page - 1) if args.page else b''
            cmd = b'\nMPDUMP ' + token + option + b'\n'
            uart.write(cmd)
            w, h, angle, pixels = receive(serial_lines(uart).__next__, token, args.timeout, lambda: uart.write(cmd))
        png = encode_png(w, h, 0 if args.panel else angle, pixels)
        args.output.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=args.output.parent, delete=False) as tmp:
            path = Path(tmp.name)
            try:
                tmp.write(png)
                tmp.close()
                os.replace(path, args.output)
            finally:
                path.unlink(missing_ok=True)
        print(args.output.resolve())
    except (OSError, ValueError, struct.error, zlib.error) as exc:
        parser.exit(1, f'Capture failed: {exc}\n')


if __name__ == '__main__':
    main()
