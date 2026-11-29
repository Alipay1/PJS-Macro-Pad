"""Windows HIL: capture the native reload splash and the first restored guest (no card writes)."""
import argparse
from pathlib import Path
import re
import secrets
import time

from dump_screen import encode_png, receive
from reader_smoke import Board, volume


def snapshot(board, path):
    token = secrets.token_hex(4).encode('ascii')
    cursor = len(board.lines)
    board.uart.write(b'\nMPDUMP ' + token + b'\n')  # no page selection; the guest can be stopped

    def read_line():
        nonlocal cursor
        if cursor == len(board.lines):
            time.sleep(.02)
            return b''
        line = board.lines[cursor]
        cursor += 1
        return line.encode('utf-8')

    w, h, angle, pixels = receive(read_line, token, 50)
    path.write_bytes(encode_png(w, h, angle, pixels))
    return pixels


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-p', '--port', required=True)
    parser.add_argument('-o', '--output', type=Path, required=True)
    args = parser.parse_args()
    args.output.mkdir(exist_ok=True, parents=True)
    if volume():
        parser.error('exit the reader and close editors before starting this test')
    board = Board(args.port)
    try:
        # Gate the first toggle on the board (Windows may have a reader without a drive letter).
        token = secrets.token_hex(4)
        begin = len(board.lines)
        board.uart.write(f'\nMPB1 {token} STATE usb\n'.encode())
        board.wait(begin, f'MPB1 {token} ESP_OK 0 ', timeout=4)
        drive = board.enter()
        if volume() != drive:
            raise RuntimeError('TF volume identity changed, not touching USB')
        start = board.settings('R')
        board.wait(start, 'reload splash submitted')
        loading = snapshot(board, args.output / 'reload-live.png')
        board.wait(start, 'card reader mode off')
        board.wait(start, 'macropad: reload:')
        board.wait(start, 'first keyboard frame submitted', timeout=30)
        count = next((int(m[1]) for line in board.lines[start:]
                      if (m := re.search(r'reload splash: (\d+) animated frames', line))), 0)
        if count < 2:
            raise RuntimeError(f'splash did not animate across the reload ({count} frames)')
        business = snapshot(board, args.output / 'keyboard-live.png')
        if loading == business or any('Guru Meditation' in s or 'guest restart failed' in s for s in board.lines[start:]):
            raise RuntimeError('business frame did not replace the splash cleanly')
        print(f'PASS: {count} animated frames; reader exited; keyboard framebuffer restored')
    finally:
        board.close()
        (args.output / 'reload-uart.log').write_text('\n'.join(s for s in board.lines if 'MPD1 ' not in s) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
