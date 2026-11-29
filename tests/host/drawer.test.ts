import { expect, test } from 'bun:test';
import { HEADER, ITEM, NEXT, PREV, SHADE, drawerHit, drawerLayout } from '../../ui/drawer';
import type { Rect } from '../../ui/bridge';
const mid=(r:Rect):[number,number]=>[r[0]+(r[2]>>1),r[1]+(r[3]>>1)];
for(const [width,height] of [[854,480],[480,854]]) {
  test(`drawer ${width}: full title, sparse last sheet, target IDs and modal boundaries`,()=>{
    for(const [rows,cols,n] of [[1,1,5],[3,5,43],[6,8,49],[2,4,2]]) {
      const d={width,height,cell:[10,64,60,60] as Rect,navigation:{rows,cols,targets:Array.from({length:n},(_,i)=>n-1-i)}};
      for(let page=0;page<Math.ceil(n/(rows*cols));page++) {
        const g=drawerLayout(d,page),hit=(x:number,y:number)=>drawerHit(d,page,x,y,true);
        expect(hit(0,0)).toBe(HEADER); expect(hit(width-1,g.head-1)).toBe(HEADER);
        expect(g.bottom).toBeLessThanOrEqual(height);expect(drawerHit(d,page,1,g.head+1,false)).toBe(-1);
        for(let i=0;i<g.capacity;i++) expect(hit(...mid(g.cell(i)))).toBe(i+g.first<n?ITEM+i+g.first:-1);
        if(g.sheets>1){expect(hit(...mid(g.prev))).toBe(page?PREV:-1);expect(hit(...mid(g.next))).toBe(page+1<g.sheets?NEXT:-1);}
        if(g.bottom<height) expect(hit(width-1,height-1)).toBe(SHADE);
      }
    }
  });
}
