#!/usr/bin/env python3
"""Measure actual framebuffer submissions after a touch, not idle guest ticks. No card writes."""
import argparse
import json
from pathlib import Path
import statistics
import time

import yaml
from dump_screen import serial_lines
from wheel_bench import FIELDS


def trace(uart, lines, x, y):
    uart.write(f'\nMPUI PERF {x} {y}\n'.encode()); uart.flush()
    samples=[]; limit=time.monotonic()+24
    while time.monotonic()<limit:
        s=next(lines)
        if b'MPUI REJECT' in s or b'MPUI CANCEL' in s or b'MPUI BUSY' in s: raise ValueError(s)
        pos=s.find(b'MPPF ')
        if pos<0: continue
        f=s[pos:].split()
        if f[1]==b'F' and len(f)==len(FIELDS)+2: samples.append(dict(zip(FIELDS,map(int,f[2:]))))
        elif f[1:]==[b'END',str(x).encode(),str(y).encode()]:
            if [r['i'] for r in samples]!=list(range(49)): raise ValueError('incomplete frame trace')
            return samples
        else: raise ValueError(s)
    raise TimeoutError('no trace from board; requires MP_BOARD_HIL')


def status(uart, lines):
    uart.write(b'\nMPUI STATE\n'); limit=time.monotonic()+8
    while time.monotonic()<limit:
        s=next(lines)
        if b'MPUI STATE ' not in s: continue
        f=s.split(b'MPUI STATE ',1)[1].strip().split(b' ',9)
        return dict(zip(('settings','view','drawer','scan','count','page','generation','revision','actions'),map(int,f[:9])),key=f[9].decode())
    raise TimeoutError('no MPUI STATE')


def summary(rows):
    up=3  # replay injects down on frames 0..2, release on 3
    t0=sum(r['interval'] for r in rows[:up+1]); p=[r for r in rows[up:] if r['present_at']]
    times=[r['present_at'] for r in p]; gaps=[b-a for a,b in zip(times,times[1:])]; peak=max(rows[up:],key=lambda r:r['tick'])
    if not p: raise ValueError('no pixels submitted after release')
    ms=lambda v:round(v/1000,2)
    return dict(submits=len(p),first_ms=ms(times[0]-t0),settled_ms=ms(times[-1]-t0),
        fps=round(1e6/statistics.mean(gaps),2) if gaps else None,max_gap_ms=ms(max(gaps)) if gaps else None,
        worst_tick_ms=ms(peak['tick']),worst_guest_ms=ms(peak['guest']),worst_fence_ms=ms(peak['fence']),
        worst_mirror_ms=ms(peak['mirror']),worst_other_ms=ms(peak['tick']-sum(peak[k] for k in ('guest','fence','mirror','poll'))),
        present_gaps_ms=list(map(ms,gaps)))


def main():
    import serial
    a=argparse.ArgumentParser(description=__doc__); a.add_argument('-p','--port',required=True);a.add_argument('--yaml',type=Path,required=True)
    a.add_argument('-n','--runs',type=int,default=4);a.add_argument('-o','--output',type=Path,required=True);a=a.parse_args()
    if not 1<=a.runs<=16: raise ValueError('runs must be 1..16')
    deck=yaml.safe_load(a.yaml.read_bytes()); base=yaml.safe_load((Path(__file__).resolve().parents[1]/'main/default_macropad.yaml').read_bytes());
    catalog={p['id']:p for p in base['pages']};catalog.update({p['id']:p for p in deck['pages']});nav=deck.get('navigation',{'grid':{'rows':2,'cols':4}}); rows=nav['grid']['rows'];cols=nav['grid']['cols']
    width,height=(854,480) if deck.get('display',{}).get('rotation',base['display']['rotation']) in (90,270) else (480,854)
    pages=list(catalog.values());start=catalog[deck['start_page']];nr=start['grid']['rows']
    targets=nav.get('pages',[p['id'] for p in pages]);capacity=rows*cols
    if (len(targets)<=capacity or deck['start_page'] not in targets[:capacity]): raise ValueError('requires multi-sheet deck with start_page on first sheet')
    head=10+min(54,max(0,height-108-nr*48-(nr-1)*10));ch=min(84,(height-head-46-12-(rows-1)*4)//rows)
    bottom=head+12+rows*ch+(rows-1)*4+46; arrow=bottom-23
    gestures=[('open',2,2,1),('next',width-35,arrow,1),('prev',35,arrow,1),('close',width-2,2,0)]
    evidence={'file':a.yaml.name,'viewport':[width,height],'grid':[rows,cols],'runs':[]}
    with serial.Serial(port=None,baudrate=115200,timeout=.2,write_timeout=2) as uart:
        uart.dtr=uart.rts=False;uart.port=a.port;uart.open();time.sleep(.18);uart.reset_input_buffer();lines=serial_lines(uart)
        origin=status(uart,lines);evidence['initial_state']=origin
        if origin['settings'] or origin['drawer'] or origin['page']!=list(catalog).index(deck['start_page'])+1 or origin['key'].rsplit('/',1)[-1]!=a.yaml.name: raise ValueError(f'unexpected starting view/profile {origin}')
        for n in range(a.runs):
            run={};evidence['runs'].append(run)
            for name,x,y,want in gestures:
                samples=trace(uart,lines,x,y); after=status(uart,lines)
                if after['drawer']!=want or after['actions']!=origin['actions'] or after['page']!=origin['page'] or after['key']!=origin['key']: raise ValueError((name,after))
                run[name]={'summary':summary(samples),'samples':samples};print(n+1,name,run[name]['summary'],flush=True)
                a.output.parent.mkdir(parents=True,exist_ok=True);a.output.write_text(json.dumps(evidence,indent=2),encoding='utf-8')
                time.sleep(.15)

if __name__=='__main__': main()
