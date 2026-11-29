"""Run allowlisted hardware operations on an MP_BOARD_HIL build; emit JSONL evidence."""
import argparse
import json
import re
import secrets
import sys
import time
from datetime import datetime, timezone
from pathlib import Path

RESOURCES = 'lcd backlight touch sd sd_power card_detect speaker mic usb uart wifi ble camera button reset'.split()


def exchange(uart, command, timeout, ticket):
    if not re.fullmatch(r'[A-Z0-9a-z_ ]{1,48}', command) or not re.fullmatch(r'[0-9a-f]{8}', ticket) or ticket == '00000000':
        raise ValueError('invalid command or ticket')
    uart.write(f'\nMPB1 {ticket} {command}\n'.encode('ascii'))
    expected = re.compile(rb'MPB1 '+ticket.encode()+rb' ([A-Z0-9_]+) (-?\d+) (-?\d+)')
    deadline = time.monotonic()+timeout
    buf = bytearray()
    while time.monotonic() < deadline:
        buf.extend(uart.read(min(uart.in_waiting or 1, 1024)))
        while b'\n' in buf:
            line, _, buf = buf.partition(b'\n')
            m = expected.fullmatch(line.rstrip(b'\r'))
            if m: return m[1].decode(), int(m[2]), int(m[3])
        if len(buf) > 4096: buf.clear()
    raise TimeoutError('no matching MPB1 response (firmware, port or deadline)')


def suite(include_camera=False):
    yield 'PING', lambda r: r == ('ESP_OK', 1, len(RESOURCES))
    yield 'INVALID', lambda r: r[0] == 'ESP_ERR_INVALID_ARG'
    for op in ['BUTTON 1', 'BUTTON 0', 'CLICK', 'MIC', 'SDTEST'] + (['CAMERA'] if include_camera else []):
        yield op, lambda r, op=op: r[0]=='ESP_OK' and (r[1:] == (int(op[-1]),1) if op.startswith('BUTTON')
            else r[1]>0 if op in ('CLICK','MIC') else True)
    for name in RESOURCES:
        if name == 'camera' and not include_camera:
            continue
        yield 'STATE '+name, lambda r, name=name: r[0]=='ESP_OK' and (
            (r[1:]==(-1,-1) or (0<=r[1]<480 and 0<=r[2]<854)) if name=='touch' else
            r[1:]==(480,854) if name=='lcd' else r[1]==115200 if name=='uart' else
            r[1]>0 and r[2]>0 if name=='camera' else r[1]==1 if name in ('sd_power','card_detect') else
            10<=r[1]<=100 if name=='backlight' else True)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('-p','--port',required=True); p.add_argument('--log', type=Path, required=True)
    p.add_argument('--timeout',type=float,default=12); p.add_argument('--command',help='one allowlisted command instead of the suite')
    p.add_argument('--camera', action='store_true', help='include capture and camera status only if a module is connected')
    a=p.parse_args()
    if a.timeout <= 0: p.error('timeout must be positive')
    from serial import Serial
    failures=0
    a.log.parent.mkdir(parents=True,exist_ok=True)
    with a.log.open('a',encoding='utf-8') as log:
        def record(**fields):
            row = dict(at=datetime.now(timezone.utc).isoformat(), port=a.port, **fields)
            text=json.dumps(row,ensure_ascii=False); print(text,flush=True); print(text,file=log,flush=True)
        try:
            with Serial(None,115200,timeout=.1,write_timeout=2) as uart:
                uart.dtr=uart.rts=False; uart.port=a.port; uart.open(); time.sleep(.2); uart.reset_input_buffer()
                for cmd, check in ([(a.command,lambda r:r[0]=='ESP_OK')] if a.command else suite(a.camera)):
                    token=f'{secrets.randbelow(0xffffffff)+1:08x}'
                    try:
                        reply=exchange(uart,cmd,a.timeout,token); ok=check(reply)
                        record(command=cmd,ticket=token,reply=reply,result='PASS' if ok else 'FAIL'); failures+=not ok
                    except (TimeoutError,ValueError) as exc:
                        record(command=cmd,ticket=token,result='FAIL',error=str(exc)); failures+=1
                        if cmd=='PING': break
        except OSError as exc:
            record(result='BLOCKED',error=str(exc)); return 2
    return int(failures>0)

if __name__=='__main__': sys.exit(main())
