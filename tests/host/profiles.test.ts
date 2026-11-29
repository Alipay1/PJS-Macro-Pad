import { expect, test } from 'bun:test';
import { FILE_BACK, FILE_NEXT, FILE_PREV, FILE_ROW, fileGeometry, fileHit, fileRows, marqueeOffset } from '../../ui/panels';
import type { Rect } from '../../ui/bridge';
const mid=(r:Rect):[number,number]=>[r[0]+(r[2]>>1),r[1]+(r[3]>>1)];
for(const [width,height] of [[854,480],[480,854]]) {
  test(`picker ${width}: includes last file, no action on empty rows or disabled arrows`,()=>{
    const d={width,height},n=fileRows(height), g=fileGeometry(d);
    const hit=(p:number,r:Rect)=>fileHit(d,...mid(r),p,2*n+1);
    expect(hit(0,g.back)).toBe(FILE_BACK);expect(hit(0,g.prev)).toBe(-1);expect(hit(0,g.next)).toBe(FILE_NEXT);
    expect(hit(2,g.prev)).toBe(FILE_PREV);expect(hit(2,g.next)).toBe(-1);
    expect(hit(2,g.row(0))).toBe(FILE_ROW+2*n);expect(hit(2,g.row(1))).toBe(-1);
  });
}
test('marquee pauses at both ends, travels the full overflow and resets',()=>{
  expect(marqueeOffset(-1,5000)).toBe(0);expect(marqueeOffset(100,899)).toBe(0);expect(marqueeOffset(100,2150)).toBe(50);
  expect(marqueeOffset(100,3400)).toBe(100);expect(marqueeOffset(100,4299)).toBe(100);expect(marqueeOffset(100,5550)).toBe(50);expect(marqueeOffset(100,6800)).toBe(0);
});
