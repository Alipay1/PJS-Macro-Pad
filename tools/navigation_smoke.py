"""Replay page navigation on an MP_BOARD_HIL build and check the actual LCD frames."""
import argparse
from dataclasses import asdict, dataclass
import json
from pathlib import Path
import secrets
import time

from dump_screen import encode_png, receive, serial_lines
from wheel_bench import collect

ROOT = Path(__file__).resolve().parents[1]


@dataclass(frozen=True)
class State:
    id: str
    number: int
    back: bool
    forward: bool
    actions: int


def probe(uart, lines, op):
    uart.write(f'\nMPNAV {op}\n'.encode('ascii'))
    deadline = time.monotonic() + 10
    while time.monotonic() < deadline:
        line = next(lines)
        if b'MPN1 ' not in line:
            continue
        f = line.split(b'MPN1 ', 1)[1].split()
        if len(f) != 7 or f[:2] != [b'END', op.encode()] or any(v not in (b'0', b'1') for v in f[4:6]):
            raise ValueError(f'unexpected response to {op}: {f}')
        return State(f[2].decode(), int(f[3]), f[4] == b'1', f[5] == b'1', int(f[6]))
    raise TimeoutError(f'no response to MPNAV {op}')


def check_pixels(image, page, state):
    w, h = image.size
    rows, cols = page['grid']['rows'], page['grid']['cols']
    grid_h = h - 108
    header = max(0, min(54, grid_h - 48*rows - 10*(rows-1)))
    cw, ch = (w-20-10*(cols-1))//cols, (grid_h-header-10*(rows-1))//rows
    explicit = any('highlight' in k for k in page['keys'])
    normal = (32, 44, 42)
    tint = None
    if 'color' in page:
        rgb = bytes.fromhex(page['color'][1:])
        tint = tuple((p*24 + base*76 + 50)//100 for p, base in zip(rgb, (16,25,24)))
    marked = []
    for k in page['keys']:
        r, c = k['at']
        on = k.get('highlight', False) if explicit else (r, c) == (0, 0)
        if on:
            marked.append(k['at'])
        pixel = image.getpixel((22+c*(cw+10), 18+header+r*(ch+10)))
        expected = tint if on else normal
        if expected and max(abs(a-b) for a,b in zip(expected, pixel)) > 8:
            raise ValueError(f'{page["id"]} key [{r},{c}] fill {pixel}, expected {expected}')
        if on and tint is None and max(abs(a-b) for a,b in zip(normal, pixel)) <= 8:
            raise ValueError(f'{page["id"]} key [{r},{c}] is not highlighted')
    # Each 30px arrow sits at the centre of its 48px hit box. Dim must still be visible.
    peaks = []
    for x, enabled in [(112, state.back), (w-112, state.forward)]:
        patch = image.crop((x-15,h-59,x+15,h-29))
        peak = sum(high for low, high in patch.getextrema())
        if peak < 120 or (peak > 420) != enabled:
            raise ValueError(f'{page["id"]} arrow at {x}: intensity {peak}, enabled={enabled}')
        peaks.append(peak)
    return {'highlighted': marked, 'arrow_peaks': peaks}


def exercise(uart, cfg, pages, out, log):
    from PIL import Image
    ids = list(pages)
    lines = serial_lines(uart)
    state = probe(uart, lines, 'S')
    if state.id != cfg['start_page'] or state.back or state.forward or state.number != ids.index(state.id)+1:
        raise ValueError(f'start at a freshly loaded start_page: {state}')
    visits, cursor = [state.id], 0

    def note(data):
        log.write(json.dumps(data, ensure_ascii=False)+'\n'); log.flush()

    def frame(name):
        time.sleep(.6)
        token = secrets.token_hex(4).encode()
        uart.write(b'\nMPDUMP '+token+b'\n')  # no preview: leave the history cursor alone
        w,h,angle,raw = receive(lines.__next__, token, 40)
        path = out/(name+'.png'); path.write_bytes(encode_png(w,h,angle,raw))
        with Image.open(path) as image:
            pixels = check_pixels(image, pages[state.id], state)
        note({'frame': path.name, 'state': asdict(state), **pixels})
        print(name, state.id, pixels, flush=True)

    def step(op):
        nonlocal cursor, state
        actions = state.actions
        if op == 'W':
            trace = collect(uart, lines); n = trace['end_page']
            if not 1 <= n <= len(ids) or (n-state.number) % len(ids) not in (1,2):
                raise ValueError(f'wheel drag went from {state.number} to {n}')
            target = ids[n-1]; got = probe(uart, lines, 'S')
            note({'wheel': trace['summary'], 'end_page': n})
        else:
            target = None
            if op == 'G':
                target = next((k['action']['goto'] for k in pages[state.id]['keys']
                               if 'goto' in k['action'] and k['action']['goto'] != state.id), None)
                if target is None:
                    raise ValueError(f'no goto to another page on {state.id}')
                actions += 1
            got = probe(uart, lines, op)
        if target is not None:
            visits[cursor+1:] = [target]
            if len(visits) > 65: visits.pop(0)
            cursor = len(visits)-1
        elif op == 'B': cursor = max(0, cursor-1)
        elif op == 'F': cursor = min(len(visits)-1, cursor+1)
        expected = State(visits[cursor], ids.index(visits[cursor])+1, cursor>0, cursor+1<len(visits), actions)
        note({'op': op, 'state': asdict(got), 'expected': asdict(expected)})
        if got != expected: raise ValueError(f'{op}: got {got}, expected {expected}')
        state = got

    frame('01-start'); step('B'); step('F')
    step('W'); frame('02-wheel'); step('G'); frame('03-goto')
    step('B'); frame('04-back'); step('F'); frame('05-forward')
    step('B'); step('W'); step('F'); frame('06-branch')
    for _ in range(68):
        has_goto = any(k['action'].get('goto',state.id) != state.id for k in pages[state.id]['keys'])
        step('G' if has_goto else 'W')
    for _ in range(64): step('B')
    step('B'); frame('07-oldest')
    for _ in range(64): step('F')
    step('F'); frame('08-newest')
    note({'passed': True, 'back_steps': 64, 'forward_steps': 64})


def main():
    import serial
    import yaml
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-p', '--port', required=True)
    parser.add_argument('--yaml', type=Path, required=True, help='copy of the installed card YAML')
    parser.add_argument('-o', '--output', type=Path, required=True, help='new evidence directory')
    args = parser.parse_args()
    cfg = yaml.safe_load(args.yaml.read_bytes())
    pages = {p['id']:p for p in yaml.safe_load((ROOT/'main/default_macropad.yaml').read_bytes())['pages']}
    pages.update((p['id'],p) for p in cfg['pages'])
    args.output.mkdir(parents=True, exist_ok=False)
    with (args.output/'navigation.jsonl').open('x',encoding='utf-8') as log, serial.Serial(port=None,baudrate=115200,timeout=.2,write_timeout=2) as uart:
        uart.dtr = uart.rts = False; uart.port = args.port; uart.open(); time.sleep(.2); uart.reset_input_buffer()
        exercise(uart, cfg, pages, args.output, log)
    print('64-step history and screen dumps passed')


if __name__ == '__main__':
    main()
