import { test, expect } from 'bun:test';
import { slots, poolTurn, wheelRadius, nearestTurn, release, spring, wrap } from '../../ui/wheel';
import { family } from '../../ui/design';
import { statePage, CAN_BACK_BIT, CAN_FORWARD_BIT, USB_BIT, ERROR_BIT, MSC_BIT, SETTINGS_BIT, type PageInfo } from '../../ui/bridge';

const page = (id: string, color: number): PageInfo => ({id,title:id,color,iconMode:'default',iconValue:'',iconPath:''});

test('custom pages use exact hex accents and do not inherit built-in icons', () => {
  const custom = family(page('my_page',0x12abcf),0);
  expect(custom.accent).toBe(0xffcfab12);
  expect(custom.tint).not.toBe(custom.accent);
  expect(custom.builtin).toBe(false);
  expect(family(page('edit',-1),0).builtin).toBe(true);
  expect(family(page('edit',0x010203),0).accent).toBe(0xff030201);
});

test('the centre stays active through wraps and two-page decks have both neighbours', () => {
  for (const visible of [3,5]) for (const count of [0,1,2,3,4,5,32,43,300]) for (const pos of [-8.25,-0.5,0,1,7.4,32.1]) {
    const turns = slots(pos,count,wheelRadius(count,visible)), indices = turns.map(i=>wrap(i,count));
    expect(new Set(turns).size).toBe(turns.length);
    expect(indices.length).toBeLessThanOrEqual(visible+1);
    if (count) expect(indices).toContain(wrap(Math.round(pos),count));
  }
  expect(slots(0,2,1).map(i=>wrap(i,2))).toEqual([1,0,1]);
  expect(slots(2,5,2)).toEqual([0,1,2,3,4]);
  expect(slots(2.3,5,2)).toEqual([0,1,2,3,4,5]);
  expect(slots(2,5,1)).toEqual([1,2,3]);
});
test('high page indices survive status flags and wrap through the last page', () => {
  for (const page of [31,32,255,256,299]) {
    expect(statePage(page | CAN_BACK_BIT | CAN_FORWARD_BIT | USB_BIT | ERROR_BIT | MSC_BIT | SETTINGS_BIT)).toBe(page);
  }
  expect(slots(299.6,300,2).map(t=>wrap(t,300))).toContain(0);
  expect(nearestTurn(299.6,0,300)).toBe(300);
});
test('swipes and fast flicks round in the direction of travel; taps do not fling', () => {
  expect(wrap(release(-0.8,57,0,74),5)).toBe(4);
  expect(release(1.55,-115,0,74)).toBe(2);
  expect(release(.31,-23,-830,74)).toBe(1);
  expect(release(.13,4,-1200,74)).toBe(0);
  expect(nearestTurn(4.4,0,5)).toBe(5);
  expect(nearestTurn(-.4,4,5)).toBe(-1);
});
test('settling is time based, retargetable and comes to rest', () => {
  for (const hz of [30,60,120]) {
    let x=1.1,v=2;
    for(let i=0;i<hz;++i) [x,v]=spring(x,v,2,1/hz);
    expect([x,v]).toEqual([2,0]);
    [x,v]=spring(x,v,1,1/hz);
    expect(x).toBeLessThan(2); expect(v).toBeLessThan(0);
  }
});


test('fixed slots include each touchable turn and only recycle at the edge', () => {
  for (const visible of [3,5]) for (const n of [1,2,3,4,5,7,32,43,300]) {
    const r=wheelRadius(n,visible), size=n===1?1:2*r+2;
    for (const pos of [-32.01,-2,-1.99,-0.01,0,0.01,1.25,32.99]) {
      const turns=Array.from({length:size},(_,i)=>poolTurn(i,pos,n,r));
      expect(new Set(turns).size).toBe(size);
      for (const t of slots(pos,n,r)) expect(turns).toContain(t);
    }
    if (n>1) {
      for(let i=0;i<size;++i) {
        const a=poolTurn(i,.99,n,r), b=poolTurn(i,1.01,n,r);
        if(a!==b) { expect(Math.abs(a-.99)).toBeGreaterThan(r); expect(Math.abs(b-1.01)).toBeGreaterThan(r); }
      }
    }
  }
});
test('wall-clock spring steps do not stretch when cadence changes', () => {
  let x=0.1,v=3;
  for (const dt of [.015,.038,.019,.022]) [x,v]=spring(x,v,1,dt);
  const [x1,v1]=spring(.1,3,1,.094);
  expect(x).toBeCloseTo(x1,8);expect(v).toBeCloseTo(v1,8);
});

import { prepareTiles } from '../../ui/tiles';
import type { Deck } from '../../ui/bridge';
test('identical layouts reuse native geometry, sparse keys use coordinates not YAML order',()=>{
  const deck={rows:2,cols:5,cell:[10,40,150,120],gap:8,keys:[{row:1,col:4,kind:'tap',label:'Save',binding:['LEFT_CTRL','S'],highlight:true}]} as Deck;
  const [a,b,c]=prepareTiles([deck,{...deck,keys:[{...deck.keys[0],row:0,col:0,highlight:false}]},{...deck,rows:1,keys:[]}]);
  expect(a.slots).toBe(b.slots); expect(a.slots).not.toBe(c.slots);
  expect(a.faces[0]).toBeUndefined();expect(a.faces[9]?.label).toBe('Save');expect(b.faces[9]).toBeUndefined();
  expect(a.faces[9]?.highlight).toBe(true); expect(b.faces[0]?.highlight).toBe(false);
  expect(a.slots[9].rect).toEqual([642,168,150,120]);expect(a.slots[9].code).toBe(260);
});
