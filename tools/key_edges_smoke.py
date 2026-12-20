"""UART-inject fixed Altium test keys, dump the board display and read actual USB reports.

Requires pyserial, hidapi, a software-deck card and a MP_BOARD_HIL +
MP_HIL_KEY_CAPTURE build. No desktop input, foreground window or card writes.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import secrets
import sys
import time

from board_hil import exchange, RESOURCES
from dump_screen import encode_png, receive, serial_lines


def frame(uart, page, output=None):
    token = secrets.token_hex(4).encode('ascii')
    option = b' S' if page == -1 else b' P%d' % page
    request = b'\nMPDUMP ' + token + option + b'\n'
    uart.write(request)
    w, h, angle, rgb = receive(serial_lines(uart).__next__, token, 40, lambda: uart.write(request))
    if output:
        output.write_bytes(encode_png(w, h, angle, rgb))
    return w, h, angle


def keyboard(mods=0, key=0):
    return bytes([1, mods, 0, key, 0, 0, 0, 0, 0])


def capture(dev, uart, worker, case):
    expected = ([keyboard(2), keyboard(2, 0x2c), keyboard(2), keyboard()] if case != 'DIRECTION'
                else [keyboard(0, 0x2c), keyboard()])
    start = last = time.monotonic()
    pending = worker.submit(exchange, uart, 'KEYTEST ' + case, 3, secrets.token_hex(4))
    reports, times = [], []
    while time.monotonic() - start < 3.5:
        data = dev.read(16, 25)  # The unchanged interrupt IN report, including its ID.
        if data:
            last = time.monotonic()
            reports.append(bytes(data))
            times.append(round(1000 * (last - start), 1))
        if pending.done() and (pending.result()[0] != 'ESP_OK' or
                              (len(reports) >= len(expected) and time.monotonic() - last > .1)):
            break
    status, kind, _ = pending.result()
    # The capture build holds the simulated contact for 350 ms. Check the
    # interval between the last press and first break, not just total time.
    split = len(expected) // 2
    held_ms = round(times[split] - times[split - 1], 1) if len(times) > split else 0
    return dict(case=case, ack=status, binding={0:'tap', 4:'sequence'}.get(kind, kind),
                reports=[r.hex(' ') for r in reports], ms=times, held_ms=held_ms,
                passed=status == 'ESP_OK' and reports == expected and times[0] < 200 and held_ms >= 200)


def main():
    import hid
    import serial

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-p', '--port', required=True)
    parser.add_argument('-o', '--output', type=Path, required=True)
    parser.add_argument('--cycles', type=int, default=5)
    args = parser.parse_args()
    if not 1 <= args.cycles <= 20:
        parser.error('cycles must be 1..20')
    devices = [d for d in hid.enumerate(0x303a, 0x8237) if d['serial_number'] == 'MP4-0001-KEYTEST'
               and d['usage_page'] == 0xff00 and d['usage'] == 1]
    if len(devices) != 1:
        raise RuntimeError('expected one USB capture-only macropad; not injecting any keys')
    args.output.mkdir(parents=True, exist_ok=True)
    dev = hid.device()
    dev.open_path(devices[0]['path'])
    try:
        with serial.Serial(None, 115200, timeout=.03, write_timeout=2) as uart, ThreadPoolExecutor(1) as worker:
            uart.dtr = uart.rts = False
            uart.port = args.port
            uart.open()
            if exchange(uart, 'PING', 3, secrets.token_hex(4)) != ('ESP_OK', 1, len(RESOURCES)):
                raise RuntimeError('unexpected UART board identity')
            status, page, previous = exchange(uart, 'KEYPAGE', 3, secrets.token_hex(4))
            if status != 'ESP_OK' or page < 0:
                raise RuntimeError('Altium route page not installed')
            try:
                dims = frame(uart, page, args.output/'ad-route.png')
                print(f'UART screen dump: ad-route page {page + 1}, panel {dims}', flush=True)
                # Navigation emits a neutral keyboard/consumer barrier. Discard only
                # those initial neutral reports, never read away a test transition.
                for _ in range(64):
                    data = dev.read(16, 100)
                    if not data: break
                    if data[0] not in (1, 2) or any(data[1:]):
                        raise RuntimeError('receiver not idle before the first case')
                else: raise RuntimeError('USB input never settled')
                with (args.output/'reports.jsonl').open('w', encoding='utf8') as log:
                    for cycle in range(1, args.cycles + 1):
                        for case in ('ROUTE', 'SEQUENCE', 'DIRECTION'):
                            record = dict(cycle=cycle, **capture(dev, uart, worker, case))
                            print(json.dumps(record), file=log, flush=True)
                            print(json.dumps(record), flush=True)
                            if not record['passed']: return 1
            finally:
                if previous != page: frame(uart, previous)
    finally:
        dev.close()
    return 0


if __name__ == '__main__':
    sys.exit(main())
