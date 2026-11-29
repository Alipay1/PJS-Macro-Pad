"""Rasterise the deck's original 32-unit line icons (Pillow, only needed to edit art)."""
from pathlib import Path
from PIL import Image, ImageDraw

OUT = Path(__file__).resolve().parents[1] / 'ui' / 'icons'
OUT.mkdir(exist_ok=True)
S = 6
INK = '#edf4eb'
CLEAR = (0, 0, 0, 0)


def make(name):
    im = Image.new('RGBA', (32*S, 32*S))
    d = ImageDraw.Draw(im)

    def points(p): return [round(x*S) for x in p]
    def rect(x, y, xx, yy, r=1, fill=INK):
        d.rounded_rectangle(points((x,y,xx,yy)), round(r*S), fill=fill)
    def ring(x,y,xx,yy,r=2):
        d.rounded_rectangle(points((x,y,xx,yy)), round(r*S), outline=INK, width=2*S)
    def oval(x,y,xx,yy,solid=False):
        d.ellipse(points((x,y,xx,yy)), fill=INK if solid else None, outline=INK, width=2*S)
    def line(*p):
        d.line(points(p), fill=INK, width=2*S, joint='curve')
        for x,y in (p[:2], p[-2:]): oval(x-0.88,y-0.88,x+0.88,y+0.88,True)
    def poly(*p): d.polygon(points(p), fill=INK)
    if name == 'edit':
        poly(7,22,9,16,21,4,27,10,15,22,7,24); line(15,26,26,26)
    elif name == 'copy':
        ring(5,5,20,21,3); rect(10,10,27,28,3,CLEAR); ring(11,11,27,28,3)
    elif name == 'paste':
        ring(6,7,26,28,3); rect(12,4,20,10,2); line(11,16,21,16); line(11,21,18,21)
    elif name == 'save':
        line(6,5,21,5,27,11,27,26,5,26,5,6); ring(9,5,19,13,1); ring(10,18,22,26,1)
    elif name == 'undo':
        line(11,6,5,12,11,18); line(6,12,17,12,22,13,25,17,25,21,23,25,19,27)
    elif name in ('left','right'):
        line(5,16,27,16); line(14,7,5,16,14,25) if name=='left' else line(18,7,27,16,18,25)
    elif name == 'tools':
        for x,y in [(5,5),(18,5),(5,18),(18,18)]: ring(x,y,x+9,y+9,2)
    elif name == 'media':
        for x,h in [(5,8),(11,18),(17,24),(23,12)]: rect(x,16-h/2,x+3,16+h/2,1.5)
    elif name == 'web':
        oval(4,4,28,28); oval(10,4,22,28); line(5,16,27,16)
    elif name == 'bluetooth':
        line(15,4,23,11,10,18); line(23,21,15,28,15,4); line(10,9,23,21)
    elif name == 'wifi':
        d.arc(points((3,6,29,32)),205,335,fill=INK,width=2*S)
        d.arc(points((8,12,24,28)),205,335,fill=INK,width=2*S)
        d.arc(points((13,18,19,24)),205,335,fill=INK,width=2*S)
        oval(14,25,18,29,True)
    elif name == 'slides':
        ring(4,6,28,22,2); line(16,22,16,27); line(11,28,16,25,21,28)
    elif name == 'goto':
        line(5,24,5,19,7,15,11,13,26,13); line(19,6,26,13,19,20)
    elif name == 'keyboard':
        ring(3,7,29,25,3)
        for x in (9,15,21): rect(x,12,x+2,14)
        line(10,20,22,20)
    elif name in ('mute','quieter','louder'):
        poly(3,12,8,12,15,6,15,26,8,20,3,20)
        if name == 'mute': line(20,12,27,20); line(27,12,20,20)
        else:
            line(20,16,28,16)
            if name == 'louder': line(24,12,24,20)
    elif name == 'play': poly(5,6,19,16,5,26); rect(21,7,24,25); rect(26,7,29,25)
    elif name == 'next': poly(6,6,22,16,6,26); rect(23,6,26,26)
    elif name == 'prev': poly(26,6,10,16,26,26); rect(6,6,9,26)
    elif name == 'search': oval(4,4,21,21); line(19,19,27,27)
    elif name == 'tab': ring(4,5,28,27,3); line(5,11,27,11); line(12,19,20,19); line(16,15,16,23)
    elif name == 'settings':
        for y,x in [(8,12),(16,21),(24,10)]: line(5,y,27,y); rect(x-2,y-3,x+2,y+3,1.5)
    elif name == 'card': line(6,11,12,5,25,5,25,27,6,27,6,11); line(15,7,15,12); line(20,7,20,12)
    elif name == 'sun':
        oval(10,10,22,22)
        for ray in [(16,3,16,6),(16,26,16,29),(3,16,6,16),(26,16,29,16),(7,7,9,9),(23,23,25,25),(7,25,9,23),(23,9,25,7)]: line(*ray)
    elif name == 'load': line(16,4,16,21); line(10,15,16,21,22,15); line(5,20,5,27,27,27,27,20)
    elif name == 'reload':
        d.arc(points((5,5,27,27)),35,305,fill=INK,width=2*S); line(26,5,26,12,19,12)
    im.resize((32,32), Image.Resampling.LANCZOS).save(OUT / (name + '.png'), optimize=True)


def wheel_faces():
    # Opaque 64x64 nearest-sampled faces: one textured quad per wheel slot. The
    # outer colour is the rail underneath it, also at the antialiased corners.
    families = [('edit','#c5e9a8','#344d38'), ('tools','#f2c595','#514034'),
                ('media','#a9dbe4','#2d4950'), ('web','#c7bbef','#443e55'), ('slides','#f0b5b0','#543b3b')]
    for name, accent, tint in families:
        icon = Image.open(OUT / (name + '.png')).convert('RGBA').resize((40*S,40*S),Image.Resampling.LANCZOS)
        for active in (False,True):
            im = Image.new('RGB',(64*S,64*S),'#101918'); d=ImageDraw.Draw(im)
            d.rounded_rectangle((0,0,64*S-1,64*S-1),18*S,fill=tint if active else '#182320',
                                outline=accent if active else '#374640',width=(2 if active else 1)*S)
            im.paste(icon,(12*S,12*S),icon)
            im.resize((64,64), Image.Resampling.LANCZOS).save(OUT / ('wheel-'+name+('-on' if active else '')+'.png'),optimize=True)


if __name__ == '__main__':
    for name in 'edit copy paste save undo left right tools media web slides goto keyboard mute quieter louder play next prev search tab settings card sun load reload bluetooth wifi'.split(): make(name)
    wheel_faces()
