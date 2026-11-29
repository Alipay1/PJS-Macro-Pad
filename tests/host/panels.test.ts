import { test, expect } from 'bun:test';
import { NONE, type Rect } from '../../ui/bridge';
import { BLE_BACK, BLE_TOGGLE, WIFI_AP, WIFI_BACK, WIFI_DISCONNECT, WIFI_NEXT, WIFI_PREV, WIFI_SCAN,
  bleBackRect, bleHit, bleToggleRect, inside, wifiGeometry, wifiHitTest, wifiPageCount, wifiRowCount } from '../../ui/panels';

const views = [{ width: 854, height: 480 }, { width: 480, height: 854 }];
const centre = (r: Rect): [number, number] => [r[0] + r[2] / 2, r[1] + r[3] / 2];
const overlap = (a: Rect, b: Rect) => a[0] < b[0] + b[2] && b[0] < a[0] + a[2] && a[1] < b[1] + b[3] && b[1] < a[1] + a[3];

test('inside is half open on the right and bottom edges', () => {
  expect(inside([10, 10, 5, 5], 10, 10)).toBe(true);
  expect(inside([10, 10, 5, 5], 14, 14)).toBe(true);
  expect(inside([10, 10, 5, 5], 15, 12)).toBe(false);
  expect(inside([10, 10, 5, 5], 12, 15)).toBe(false);
  expect(inside([10, 10, 5, 5], 9, 12)).toBe(false);
});

test('network rows and pages follow the viewport height', () => {
  expect(wifiRowCount(480)).toBe(4);
  expect(wifiRowCount(854)).toBe(10);
  expect(wifiRowCount(100)).toBe(1);
  expect([0, 4, 5, 9].map(n => wifiPageCount(n, 480))).toEqual([1, 1, 2, 3]);
});

test('every Wi-Fi control hits itself, stays on screen and overlaps no other control', () => {
  for (const d of views) {
    const g = wifiGeometry(d);
    const controls: [Rect, number][] = [[g.back, WIFI_BACK], [g.scan, WIFI_SCAN], [g.prev, WIFI_PREV], [g.next, WIFI_NEXT], [g.disconnect, WIFI_DISCONNECT]];
    for (const [rect, code] of controls) {
      const [x, y] = centre(rect);
      expect(wifiHitTest(d, x, y, 0, 0, true)).toBe(code);
    }
    const rows = Array.from({ length: wifiRowCount(d.height) }, (_, i) => g.ap(i));
    const all = [...controls.map(c => c[0]), ...rows];
    for (let i = 0; i < all.length; i++) for (let j = i + 1; j < all.length; j++) expect(overlap(all[i], all[j])).toBe(false);
    for (const r of all) {
      expect(r[0]).toBeGreaterThanOrEqual(0);
      expect(r[1]).toBeGreaterThanOrEqual(0);
      expect(r[0] + r[2]).toBeLessThanOrEqual(d.width);
      expect(r[1] + r[3]).toBeLessThanOrEqual(d.height);
    }
  }
});

test('disconnect only answers while connected', () => {
  for (const d of views) {
    const [x, y] = centre(wifiGeometry(d).disconnect);
    expect(wifiHitTest(d, x, y, 0, 0, false)).toBe(NONE);
  }
});

test('network rows map to scan list indices on every page', () => {
  const d = views[0], g = wifiGeometry(d), rows = wifiRowCount(d.height);
  for (let page = 0; page < 3; page++) for (let row = 0; row < rows; row++) {
    const [x, y] = centre(g.ap(row));
    const index = page * rows + row;
    expect(wifiHitTest(d, x, y, page, 10, false)).toBe(index < 10 ? WIFI_AP + index : NONE);
  }
});

test('Bluetooth panel has a back button and one toggle', () => {
  for (const d of views) {
    expect(bleHit(d, ...centre(bleBackRect()))).toBe(BLE_BACK);
    expect(bleHit(d, ...centre(bleToggleRect(d)))).toBe(BLE_TOGGLE);
    expect(bleHit(d, d.width / 2, 200)).toBe(NONE);
    expect(overlap(bleBackRect(), bleToggleRect(d))).toBe(false);
  }
});
