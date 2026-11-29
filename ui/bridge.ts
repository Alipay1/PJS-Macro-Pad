export const NONE = -1, WHEEL = -4, GEAR = -5, HISTORY_BACK = -6, HISTORY_FORWARD = -7;
export const SLIDER = 1, MSC = 3, SAVE = 4, LOAD = 5, CLOSE = 6, BLE = 7, WIFI = 8;
export const USB_BIT = 1 << 24, ERROR_BIT = 1 << 25, MSC_BIT = 1 << 27, SETTINGS_BIT = 1 << 29;
export const CAN_BACK_BIT = 1 << 16, CAN_FORWARD_BIT = 1 << 17;
// mp_bridge.c::js_state puts the whole page index below the status flags.
export const statePage = (state: number) => state & 0xffff;
export type Rect = [number, number, number, number];
export type PageInfo = {
  id: string; title: string; color: number;
  iconMode: 'default'|'ascii'|'image'; iconValue: string; iconPath: string;
};
export type IconBitmap = { width: number; height: number; rgba: ArrayBuffer };
export type Key = { row: number; col: number; label: string; highlight: boolean; kind: 'tap'|'hold'|'consumer'|'goto'|'sequence'; binding: string[] };
export type Deck = {
  page: number; generation: number; pages: PageInfo[]; rows: number; cols: number; keys: Key[];
  width: number; height: number; cell: Rect; gap: number; counter: Rect; back: Rect; wheel: Rect; forward: Rect; gear: Rect;
  navigation: {rows: number; cols: number; targets: number[]};
  wheelSlots: number; wheelPitch: number; track: Rect;
  controls: Record<number, Rect>;
};
export type BleStatus = { state: number; enabled: boolean; reports: number; errors: number };
export type WifiAp = { ssid: string; rssi: number; channel: number; auth: number };
export type WifiStatus = { state: number; revision: number; started: boolean; scanning: boolean; connected: boolean; ssid: string; ip: string; channel: number; reason: number; aps: WifiAp[] };
export type Settings = { activeKey:string; filesRevision:number; fileCount:number; filesScanning:boolean; filesError:number; brightness: number; msc: boolean; busy: boolean; message: string; view: number; ble: BleStatus; wifi: WifiStatus };
interface MacropadBridge {
  config(): Deck;
  config(page: number): Pick<Deck,'page'|'rows'|'cols'|'keys'|'cell'>;
  icon(path: string): IconBitmap | undefined;
  state(): number;
  nowMs(): number;
  touch(phase: number, x: number, y: number): number;
  selectPage(index: number, generation: number): boolean;
  drawerSettled():boolean;
  drawerPaint(sheet:number,pressedOrdinal:number):void;
  drawer(command: number, generation: number): boolean; // -2 open, -1 close, otherwise shortcut ordinal
  settingsTouch(phase: number, x: number, y: number): number;
  settings(): string;
  files(start:number, count:number, revision:number): string[];
  chooseFile(index:number, revision:number): boolean;
  settingsBack(): void;
  bleSetActive(active: boolean): number;
  wifiScan(): number;
  wifiConnect(index: number, password: string): number;
  wifiDisconnect(): number;
  brightness(): number;
}
declare global { var macropad: MacropadBridge; }
export const bridge = (): MacropadBridge => globalThis.macropad;
