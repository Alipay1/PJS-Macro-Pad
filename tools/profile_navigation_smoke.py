"""P4 HIL: navigate by touch, compare real framebuffer regions, switch and (optionally) save a scratch profile.

No UI automation or host drive-letter assumptions. Only --scratch is ever saved; --profile remains active at exit.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import time

from PIL import Image, ImageChops
import yaml
from reader_smoke import Board
from reader_reload_smoke import snapshot

ROOT = Path(__file__).resolve().parents[1]


def check(ok, message):
    if not ok:
        raise ValueError(message)


class Run:
    def __init__(self, board, out):
        self.board, self.out, self.evidence = board, out, []

    def record(self, **data):
        self.evidence.append(data)
        print(json.dumps(data, ensure_ascii=False), flush=True)

    def command(self, cmd, prefix, timeout=10):
        mark = len(self.board.lines)
        self.board.uart.write(('\n' + cmd + '\n').encode('ascii'))
        self.board.uart.flush()
        until = time.monotonic() + timeout
        i = mark
        while time.monotonic() < until:
            while i < len(self.board.lines):
                line = self.board.lines[i]; i += 1
                if prefix in line:
                    return line[line.index(prefix):]
                if re.search(r'MPUI (?:REJECT|CANCEL|BUSY)|MPN1 (?:BUSY|CANCEL|ERR)', line):
                    raise ValueError(f'{cmd}: {line}')
            time.sleep(.015)
        raise TimeoutError(cmd)

    def state(self):
        s = self.command('MPUI STATE', 'MPUI STATE ').split(' ', 11)
        names = ['open','view','drawer','scan','count','page','generation','revision','actions']
        return dict(zip(names, map(int,s[2:11])), key=s[11])

    def tap(self,x,y):
        self.command(f'MPUI {x} {y}', f'MPUI END {x} {y}')

    def frame(self,name):
        dest = self.out / (name + '.png')
        snapshot(self.board,dest)
        image = Image.open(dest).convert('RGB')
        self.record(frame=dest.name, size=image.size, sha256=hashlib.sha256(dest.read_bytes()).hexdigest())
        return image

    def settings(self):
        s = self.state()
        if s['open'] and s['view'] == 3: self.tap(34,30); s=self.state()
        if not s['open']: self.tap(self.w-43,self.h-44); s=self.state()
        check(s['open'] and s['view']==0, f'settings not reached: {s}')

    def picker(self):
        self.settings()
        self.tap(3*self.w//4,self.ry+self.rh//2)
        until = time.monotonic()+15
        while True:
            s=self.state()
            if s['open'] and s['view']==3 and not s['scan']: break
            if time.monotonic()>until: raise TimeoutError('file scan')
            time.sleep(.12)
        keys=[]
        for i in range(s['count']):
            prefix=f'MPUI FILE {i} '
            keys.append(self.command(f'MPUI FILE {i}', prefix)[len(prefix):])
        self.record(files=keys, revision=s['revision'])
        return keys

    def choose(self,key,tag,valid=True,capture=False):
        keys=self.picker(); check(key in keys,f'{key!r} absent: {keys}')
        which=keys.index(key); rows=(self.h-132)//56
        for _ in range(which//rows): self.tap(self.w-45,self.h-34)
        if capture: self.frame('picker-'+tag)
        before=self.state(); mark=len(self.board.lines)
        self.tap(self.w//2,62+which%rows*56+24)
        self.board.wait(mark,'reload splash submitted',15)
        if capture: self.frame('loading-'+tag)
        self.board.wait(mark,'first keyboard frame submitted',45)
        after=self.state()
        if valid:
            check(not after['open'] and after['key']==key and after['generation']!=before['generation'],f'wrong selected snapshot: {after}')
        else:
            self.board.wait(mark,'reload rejected:',10)
            check(after['key']==before['key'] and after['generation']==before['generation'] and after['view']==3,'bad YAML replaced live profile')
        self.record(selection=key, accepted=valid, generation=after['generation'], active=after['key'])

    def exercise(self, args):
        cfg=yaml.safe_load(args.yaml.read_bytes()); base=yaml.safe_load((ROOT/'main/default_macropad.yaml').read_bytes())
        pages={p['id']:p for p in base['pages']}; pages.update({p['id']:p for p in cfg['pages']}); ids=list(pages)
        nav=cfg['navigation']; targets=nav.get('pages',ids); rows=nav['grid']['rows']; cols=nav['grid']['cols']; cap=rows*cols
        # Do not select or save anything until a non-mutating board dump establishes the actual orientation.
        self.w,self.h=self.frame('initial').size; self.rh=(self.h-20-50-34-50)//5; self.ry=60+2*(self.rh+10)
        self.choose(args.profile,'active',capture=True)
        start=self.state(); check(start['page']==ids.index(cfg['start_page'])+1,'wrong start_page')
        closed=self.frame('home'); self.tap(1,1); time.sleep(.22); opened=self.frame('drawer'); check(self.state()['drawer']==1,'left edge did not open')
        check(ImageChops.difference(closed,opened).getbbox(),'open drawer did not paint')
        self.tap(self.w-1,1); time.sleep(.35); again=self.frame('drawer-closed'); check(self.state()['drawer']==0,'right edge did not close')
        check(not ImageChops.difference(closed,again).getbbox(),'closed framebuffer differs from initial home')
        def jump(which,tag):
            s=self.state(); page=ids[s['page']-1]; nr=pages[page]['grid']['rows']; head=10+min(54,max(0,self.h-88-20-nr*48-(nr-1)*10))
            sheets=(len(targets)+cap-1)//cap; footer=46 if sheets>1 else 0
            ch=min(84,(self.h-head-footer-12-(rows-1)*4)//rows); cw=(self.w-12-(cols-1)*4)//cols
            bottom=head+12+rows*ch+(rows-1)*4+footer
            here=targets.index(page)//cap if page in targets else 0; want=which//cap
            self.tap(self.w-1,2); time.sleep(.24)
            for _ in range(abs(want-here)): self.tap(36 if want<here else self.w-36,bottom-footer//2)
            image=self.frame('drawer-'+tag); signatures=[]
            for slot in range(min(cap,len(targets)-want*cap)):
                sz=min(52,ch-5,cw-6); ix=(cw-sz)/2 if cw<100 else 8
                x=int(6+(slot%cols)*(cw+4)+ix+sz-24); y=int(head+6+(slot//cols)*(ch+4)+(ch-sz)/2+sz-19)
                crop=image.crop((x+3,y+3,x+25,y+17))
                data=crop.tobytes(); mask=bytes(int(min(data[k:k+3])>165) for k in range(0,len(data),3))
                signatures.append(hashlib.sha256(mask).hexdigest()[:10])
                check(6<sum(mask)<len(mask)-6,f'no visible digits in badge at {x},{y}')
            check(len(signatures)==len(set(signatures)), 'duplicate badge bitmaps for distinct destinations')
            slot=which%cap; self.tap(6+(slot%cols)*(cw+4)+cw//2,head+6+(slot//cols)*(ch+4)+ch//2)
            a=self.state(); check(not a['drawer'] and a['page']==ids.index(targets[which])+1 and a['actions']==s['actions'],f'incorrect jump: {a}')
            self.record(jump=targets[which],page=a['page'],sheet=want+1,badge_masks=signatures,actions=a['actions'])
        # A tap on the shade above the gear must dismiss, not open settings.
        nrows=pages[cfg['start_page']]['grid']['rows']; head=10+min(54,max(0,self.h-108-nrows*48-(nrows-1)*10))
        footer=46 if len(targets)>cap else 0; ch=min(84,(self.h-head-footer-12-(rows-1)*4)//rows)
        if head+12+rows*ch+(rows-1)*4+footer < self.h-44:
            self.tap(1,1); time.sleep(.24); self.tap(self.w-43,self.h-44); time.sleep(.24)
            a=self.state();check(not a['drawer'] and not a['open'] and a['actions']==start['actions'],'shade leaked to gear/key')
            self.record(shade='dismissed without hitting gear or HID')
        first=next(i for i,t in enumerate(targets) if t!=cfg['start_page']); jump(first,'first'); self.frame('jump-first')
        self.command('MPNAV B','MPN1 END B '); check(self.state()['page']==start['page'],'drawer omitted from history')
        self.command('MPNAV F','MPN1 END F '); check(self.state()['page']==ids.index(targets[first])+1,'forward history failed')
        jump(len(targets)-1,'last'); self.frame('jump-last')
        self.settings(); a=self.frame('settings-name-a'); time.sleep(1.05); b=self.frame('settings-name-b')
        half=(self.w-30)//2
        for left in (10,20+half):
            box=(left+139,self.ry+4,left+half-12,self.ry+self.rh-4)
            check(ImageChops.difference(a.crop(box),b.crop(box)).getbbox(),'long filename did not scroll in both buttons')
            label=(left+10,self.ry+4,left+132,self.ry+self.rh-4)
            check(not ImageChops.difference(a.crop(label),b.crop(label)).getbbox(),'filename overwrote its button label')
        self.record(marquee='both names moved; labels remained fixed')
        if args.bad: self.choose(args.bad,'invalid',False,True); self.frame('rejected')
        if args.scratch:
            check(args.scratch!=args.profile and args.scratch.startswith('configs/'),'Save requires an independent, explicitly named scratch file')
            self.choose(args.scratch,'scratch'); self.settings(); before=self.state(); mark=len(self.board.lines)
            check(before['key']==args.scratch,'refusing to save wrong profile')
            self.tap(self.w//4,self.ry+self.rh//2); self.board.wait(mark,'saved YAML: '+args.scratch)
            self.record(saved=args.scratch)
            self.choose(args.scratch,'reread'); self.choose(args.profile,'restore')
        elif args.bad: self.choose(args.profile,'restore')
        self.frame('final-home')


def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('-p','--port',required=True)
    p.add_argument('--profile',required=True,help='relative key of upgraded, long-named profile')
    p.add_argument('--yaml',type=Path,required=True,help='host readback of that same YAML')
    p.add_argument('--bad',help='optional invalid profile (must already be on card)')
    p.add_argument('--scratch',help='optional disposable profile; WILL save it through the settings button')
    p.add_argument('-o','--output',type=Path,required=True); a=p.parse_args(); a.output.mkdir(parents=True,exist_ok=True)
    board=Board(a.port); run=Run(board,a.output)
    try:
        run.exercise(a)
        check(not any('Guru Meditation' in l or 'guest restart failed' in l for l in board.lines),'device failure in UART log')
        run.record(result='PASS')
    finally:
        board.close(); (a.output/'evidence.json').write_text(json.dumps(run.evidence,ensure_ascii=False,indent=2),encoding='utf-8')
        (a.output/'uart.log').write_text('\n'.join(l for l in board.lines if 'MPD1 ' not in l)+'\n',encoding='utf-8')

if __name__=='__main__': main()
