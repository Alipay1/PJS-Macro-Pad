import type { Deck, Rect } from './bridge';
import { inside } from './panels';

export const HEADER = -101, PREV = -102, NEXT = -103, SHADE = -104, ITEM = 100000;
type Layout = Pick<Deck,'width'|'height'|'cell'|'navigation'>;
export function drawerLayout(d: Layout, sheet: number) {
  const {rows,cols,targets} = d.navigation, capacity = rows * cols;
  const sheets = Math.ceil(targets.length / capacity), head = d.cell[1];
  const footer = sheets > 1 ? 46 : 0, gap = 4, margin = 6;
  const ch = Math.min(84, Math.floor((d.height-head-footer-margin*2-(rows-1)*gap)/rows));
  const cw = Math.floor((d.width-margin*2-(cols-1)*gap)/cols);
  const bottom = head + margin*2 + rows*ch + (rows-1)*gap + footer;
  const prev:Rect=[margin,bottom-footer,64,footer], next:Rect=[d.width-margin-64,bottom-footer,64,footer];
  const cell = (slot:number):Rect => [margin+slot%cols*(cw+gap),head+margin+Math.floor(slot/cols)*(ch+gap),cw,ch];
  return {capacity,sheets,head,bottom,prev,next,cell,first:sheet*capacity};
}
export function drawerHit(d:Layout, sheet:number, x:number, y:number, open:boolean) {
  if(x<0 || x>=d.width || y<0 || y>=d.height) return -1;
  const g=drawerLayout(d,sheet);
  if (y<g.head) return HEADER;
  if (!open) return -1;
  if (g.sheets>1 && inside(g.prev,x,y)) return sheet>0?PREV:-1;
  if (g.sheets>1 && inside(g.next,x,y)) return sheet+1<g.sheets?NEXT:-1;
  for(let i=0;i<g.capacity && g.first+i<d.navigation.targets.length;i++)
    if(inside(g.cell(i),x,y)) return ITEM+g.first+i;
  return y>=g.bottom ? SHADE : -1;
}
