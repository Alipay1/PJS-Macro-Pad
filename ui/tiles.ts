import type { Deck, Rect } from './bridge';
import { fit, keyIcon, legend } from './design';

export type Face = {label:string; binding:string; icon:string; highlight:boolean};
export type Slot = { rect:Rect; code:number; tight:boolean; iconRect:Rect; labelRect:Rect; legendRect:Rect;
  emptyRect:Rect; labelFont:string; labelEm:number; inner:number };
export type TilePage = {slots:Slot[]; faces:(Face|undefined)[]};

// Geometry is invariant for a given grid. Return the *same* slot objects and
// rects for equal grids so a page turn never dirties ten layout subtrees.
export function prepareTiles(decks:Deck[]):TilePage[] {
  const layouts = new Map<string,Slot[]>();
  return decks.map(d=>{
    const [x,y,w,h]=d.cell, id=[d.rows,d.cols,x,y,w,h,d.gap].join(':');
    let slots=layouts.get(id);
    if (!slots) {
      slots=[]; const tight=h<92||w<106, pad=w<110?8:16, inner=w-2*pad;
      for(let r=0;r<d.rows;r++) for(let c=0;c<d.cols;c++) {
        slots.push({rect:[x+c*(w+d.gap),y+r*(h+d.gap),w,h], code:(r<<8)|c, tight, inner,
          iconRect:[pad,16,32,32], emptyRect:[w/2-8,h/2-1,16,2],
          labelRect:[pad,tight?Math.max(0,(h-20)/2):h-65,inner,tight?20:34],
          legendRect:[pad,h-29,inner,22],labelFont:tight?'text-base':w<152?'text-lg':'text-2xl',labelEm:tight?16:w<152?18:24});
      }
      layouts.set(id,slots);
    }
    const faces:(Face|undefined)[]=Array(slots.length);
    for(const k of d.keys) {
      const i=k.row*d.cols+k.col, s=slots[i];
      faces[i]={label:fit(k.label,s.inner,s.labelEm),binding:s.tight?'':fit(legend(k),s.inner,14),icon:keyIcon(k),highlight:k.highlight};
    }
    return {slots,faces};
  });
}
