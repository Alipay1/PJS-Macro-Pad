"""Exercise the actual ST7123 owner before, during and after Windows MSC re-enumeration.
No coordinates are injected. Leave the panel untouched for --idle; a finger test uses --finger instead.
"""
import argparse
import json
from pathlib import Path
import re
import secrets
import sys
import time
from datetime import datetime, timezone
from reader_smoke import Board, volume


def command(b, name):
    token = f'{secrets.randbelow(0xffffffff)+1:08x}'
    prefix = f'MPB1 {token} '
    start = len(b.lines)
    b.uart.write(f'\nMPB1 {token} {name}\n'.encode()); b.uart.flush()
    b.wait(start, prefix, 4)
    line = next(line for line in b.lines[start:] if line.startswith(prefix))
    m = re.fullmatch(re.escape(prefix) + r'(\w+) (-?\d+) (-?\d+)', line)
    if not m:
        raise RuntimeError('malformed reply: ' + line)
    return m[1], int(m[2]), int(m[3])


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('-p', '--port', required=True)
    p.add_argument('--log', type=Path, required=True, help='JSONL metrics; UART saved alongside')
    p.add_argument('--cycles', type=int, default=3)
    mode = p.add_mutually_exclusive_group()
    mode.add_argument('--idle', action='store_true', help='also reject any unsolicited press/lift')
    mode.add_argument('--finger', action='store_true', help='manual finger test only; no USB mode change')
    p.add_argument('--seconds', type=int, default=20, help='manual finger test window')
    a = p.parse_args()
    if not 1 <= a.cycles <= 12 or not 2 <= a.seconds <= 120: p.error('invalid test bounds')
    a.log.parent.mkdir(parents=True, exist_ok=True)
    board = Board(a.port); failures = []
    try:
        with a.log.open('w', encoding='utf-8') as log:
            def record(stage, **fields):
                row = dict(at=datetime.now(timezone.utc).isoformat(), stage=stage, **fields)
                text = json.dumps(row, ensure_ascii=False); print(text, flush=True); print(text, file=log, flush=True)
            previous = None
            def sample(stage):
                nonlocal previous
                stat = command(board, 'TOUCHSTAT'); err = command(board, 'TOUCHERR')
                edges = command(board, 'TOUCHEDGES'); state = command(board, 'STATE touch')
                if any(r[0] != 'ESP_OK' for r in (stat,err,edges)): raise RuntimeError('no live touch sampler')
                row = dict(polls=stat[1], io=err[1], invalid=err[2], down=edges[1], up=edges[2], state=state)
                now = time.monotonic()
                if previous is not None and now - previous[0] >= .75:
                    row['polls_per_second'] = round((stat[1] - previous[1]) / (now - previous[0]), 1)
                    if row['polls_per_second'] < 20:
                        failures.append(stage + ': sampling stalled or below 20 polls/s')
                previous = now, stat[1]
                record(stage, **row)
                if state[0] != 'ESP_OK': failures.append(stage + ': sample not ready')
                return row
            first = sample('baseline')
            if a.finger:
                print('请在屏幕安全空白区域按下、滑动并抬起，不要按宏键。', flush=True)
                deadline = time.monotonic() + a.seconds
                i = 0
                while time.monotonic() < deadline:
                    time.sleep(1); i += 1; sample(f'finger-{i}')
            else:
                if command(board, 'STATE usb')[1] or volume(): raise RuntimeError('start in keyboard mode')
                for i in range(a.cycles):
                    drive = board.enter()
                    try:
                        # Read directory only, on the product/serial-qualified FAT drive.
                        if drive != volume(): raise RuntimeError('MSC identity changed')
                        next(drive.iterdir(), None)
                        for j in range(4): time.sleep(1); sample(f'msc-{i+1}.{j+1}')
                    finally:
                        board.leave(drive)
                    for j in range(3): time.sleep(1); sample(f'hid-{i+1}.{j+1}')
            last = sample('end')
            if last['polls'] <= first['polls'] or last['io'] != first['io'] or last['invalid'] != first['invalid']:
                failures.append('no progress, transfer failure, corrupt report or restart')
            if a.idle and (last['down'],last['up']) != (first['down'],first['up']): failures.append('unexpected idle contact')
            if a.finger and (last['down'] <= first['down'] or last['up'] <= first['up']): failures.append('missing physical press/lift')
            if any('Guru Meditation' in line or 'ESP-ROM:' in line for line in board.lines): failures.append('reboot during test')
            record('verdict', result='FAIL' if failures else 'PASS', failures=failures)
    except (OSError, RuntimeError) as exc:
        with a.log.open('a', encoding='utf-8') as log:
            print(json.dumps(dict(at=datetime.now(timezone.utc).isoformat(), stage='verdict',
                                  result='FAIL', error=str(exc)), ensure_ascii=False), file=log)
        raise
    finally:
        board.close(); a.log.with_suffix('.uart.log').write_text('\n'.join(board.lines),encoding='utf-8')
    return int(bool(failures))

if __name__ == '__main__':
    try: sys.exit(main())
    except (OSError, RuntimeError) as exc: sys.exit(str(exc))
