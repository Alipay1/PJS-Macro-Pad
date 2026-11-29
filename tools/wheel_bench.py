#!/usr/bin/env python3
"""Replay a wheel-only drag on the board and collect frame timings over the debug UART."""
import argparse
import json
import math
from pathlib import Path
import statistics
import sys
import time

from dump_screen import serial_lines

FIELDS = 'i interval tick guest poll fence mirror bytes present_at'.split()


def stats(rows):
    moves = rows[1:19]  # move 1 is below drag slop; release is sample 19
    submitted = [row['present_at'] for row in moves if row['present_at']]
    gaps = [b - a for a, b in zip(submitted, submitted[1:])]
    if len(gaps) < 2:
        raise ValueError('the drag did not produce enough frames')

    def ms(key):
        return round(statistics.mean(row[key] for row in moves) / 1000, 2)

    other = [r['tick'] - r['guest'] - r['poll'] - r['fence'] - r['mirror'] for r in moves]
    return {
        'frames': len(submitted), 'drag_fps': round(1e6 / statistics.mean(gaps), 2),
        'interval_ms': round(statistics.mean(gaps) / 1000, 2),
        'p95_ms': round(sorted(gaps)[math.ceil(len(gaps) * .95) - 1] / 1000, 2),
        'guest_ms': ms('guest'), 'touch_ms': ms('poll'), 'fence_ms': ms('fence'),
        'mirror_ms': ms('mirror'), 'other_tick_ms': round(statistics.mean(other) / 1000, 2),
        'mirror_KiB': round(statistics.mean(r['bytes'] for r in moves) / 1024, 1),
        'release_tick_ms': round(rows[19]['tick'] / 1000, 2),
    }


def collect(uart, lines):
    uart.write(b'\nMPWHEEL\n')  # Do not retry automatically: this actually turns the wheel.
    rows = []
    deadline = time.monotonic() + 50
    while time.monotonic() < deadline:
        line = next(lines)
        start = line.find(b'MPW1 ')
        if start == -1:
            continue
        fields = line[start:].split()
        if fields[1:2] == [b'F'] and len(fields) == len(FIELDS) + 2:
            rows.append(dict(zip(FIELDS, map(int, fields[2:]))))
        elif fields[1:2] == [b'END'] and len(fields) == 3:
            if [r['i'] for r in rows] != list(range(49)):
                raise ValueError('incomplete frame trace')
            return {'end_page': int(fields[2]), 'summary': stats(rows), 'samples': rows}
        else:
            raise ValueError('board: ' + line.decode('ascii', 'replace').strip())
    raise TimeoutError('no complete trace; use the debug UART and a multi-page deck, not settings')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-p', '--port', required=True)
    parser.add_argument('-n', '--runs', type=int, default=3)
    parser.add_argument('-o', '--output', type=Path)
    args = parser.parse_args()
    if not 1 <= args.runs <= 32:
        parser.error('--runs must be 1..32')
    try:
        import serial
    except ImportError:
        parser.exit(1, 'Install pyserial: python -m pip install pyserial\n')
    results = []
    with serial.Serial(port=None, baudrate=115200, timeout=.25, write_timeout=2) as uart:
        uart.dtr = uart.rts = False
        uart.port = args.port
        uart.open()
        time.sleep(.2)
        uart.reset_input_buffer()
        lines = serial_lines(uart)
        for _ in range(args.runs):
            result = collect(uart, lines)
            results.append(result)
            print(f"page {result['end_page']}: {json.dumps(result['summary'])}", flush=True)
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(json.dumps(results, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError) as exc:
        sys.exit(f'Wheel replay failed: {exc}')
