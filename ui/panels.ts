import { NONE, type Deck, type Rect } from './bridge';

// Geometry and hit testing of the Bluetooth and Wi-Fi settings panels. These are pure functions of the
// viewport, so host tests cover them; app.tsx only draws the rectangles and reacts to the codes.
type Size = Pick<Deck, 'width' | 'height'>;

export const inside = (r: Rect, x: number, y: number) =>
  x >= r[0] && x < r[0] + r[2] && y >= r[1] && y < r[1] + r[3];

export const BLE_BACK = 1001, BLE_TOGGLE = 1002;
export const bleBackRect = (_d?: Size): Rect => [12, 8, 48, 44];
export const bleToggleRect = (d: Size): Rect => [14, d.height - 96, d.width - 28, 58];
export const bleHit = (d: Size, x: number, y: number) =>
  inside(bleBackRect(), x, y) ? BLE_BACK : inside(bleToggleRect(d), x, y) ? BLE_TOGGLE : NONE;

export const WIFI_BACK = 2001, WIFI_SCAN = 2002, WIFI_PREV = 2003, WIFI_NEXT = 2004, WIFI_DISCONNECT = 2005;
export const WIFI_AP = 3000; // WIFI_AP + index of the network in the scan list
const AP_PITCH = 66;

export const wifiRowCount = (height: number) => Math.max(1, Math.floor((height - 176) / AP_PITCH));
export const wifiPageCount = (aps: number, height: number) => Math.max(1, Math.ceil(aps / wifiRowCount(height)));

export const wifiGeometry = (d: Size) => ({
  back: [12, 8, 48, 44] as Rect,
  scan: [d.width - 144, 8, 132, 44] as Rect,
  prev: [14, d.height - 66, 52, 52] as Rect,
  next: [76, d.height - 66, 52, 52] as Rect,
  disconnect: [d.width - 180, d.height - 66, 166, 52] as Rect,
  ap: (row: number): Rect => [14, 92 + row * AP_PITCH, d.width - 28, 58],
});

export function wifiHitTest(d: Size, x: number, y: number, page: number, apCount: number, connected: boolean) {
  const g = wifiGeometry(d);
  if (inside(g.back, x, y)) return WIFI_BACK;
  if (inside(g.scan, x, y)) return WIFI_SCAN;
  if (inside(g.prev, x, y)) return WIFI_PREV;
  if (inside(g.next, x, y)) return WIFI_NEXT;
  if (connected && inside(g.disconnect, x, y)) return WIFI_DISCONNECT;
  const rows = wifiRowCount(d.height);
  for (let row = 0; row < rows; row++) {
    const index = page * rows + row;
    if (index < apCount && inside(g.ap(row), x, y)) return WIFI_AP + index;
  }
  return NONE;
}

// File picker owns a snapshot revision; drawing and release hit-testing use the same rows.
export const FILE_BACK=4100, FILE_PREV=4101, FILE_NEXT=4102, FILE_ROW=5000;
export const fileRows=(height:number)=>Math.max(1,Math.floor((height-132)/56));
export const fileGeometry=(d:Size)=>({back:bleBackRect(),prev:[14,d.height-59,56,49] as Rect,
  next:[d.width-70,d.height-59,56,49] as Rect, row:(i:number):Rect=>[14,62+i*56,d.width-28,50]});
export function fileHit(d:Size,x:number,y:number,page:number,count:number) {
  const g=fileGeometry(d), rows=fileRows(d.height);
  if(inside(g.back,x,y)) return FILE_BACK;
  if(page>0 && inside(g.prev,x,y)) return FILE_PREV;
  if((page+1)*rows<count && inside(g.next,x,y)) return FILE_NEXT;
  for(let i=0;i<rows && page*rows+i<count;i++) if(inside(g.row(i),x,y)) return FILE_ROW+page*rows+i;
  return NONE;
}
export function marqueeOffset(overflow:number,elapsed:number) {
  if(overflow<=0) return 0;
  const hold=900, sweep=overflow*25, t=elapsed%(2*hold+2*sweep);
  return Math.round(t<hold?0:t<hold+sweep?(t-hold)/25:t<2*hold+sweep?overflow:overflow-(t-2*hold-sweep)/25);
}
