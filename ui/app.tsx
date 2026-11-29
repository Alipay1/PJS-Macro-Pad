import { For, Index, Show, batch, createEffect, createMemo, createSelector, createSignal, onMount } from 'solid-js';
import { Text, View, Image } from '@pocketjs/framework/components';
import { onFrame } from '@pocketjs/framework/lifecycle';
import { createJumpBatch, type JumpBatch } from '@pocketjs/framework/animation';
import { createGesture } from '@pocketjs/framework/gesture';
import { registerTexture } from '@pocketjs/framework/solid';
import { getOps } from '@pocketjs/framework/host';
import { createOsk, Osk, oskHeight } from '@pocketjs/framework/osk';
import { bridge, statePage, NONE, WHEEL, GEAR, HISTORY_BACK, HISTORY_FORWARD, CAN_BACK_BIT, CAN_FORWARD_BIT,
  SLIDER, MSC, SAVE, LOAD, CLOSE, BLE, WIFI, USB_BIT, MSC_BIT, ERROR_BIT, SETTINGS_BIT,
  type Deck, type Settings, type Rect, type PageInfo } from './bridge';
import { art, box, card, dim, family, fit, ink, line, muted, text, well } from './design';
import product from './product.json';
import { clamp, nearestTurn, poolTurn, release, slots, spring, wheelRadius, wrap } from './wheel';

import { HEADER, PREV, NEXT, SHADE, ITEM, drawerLayout, drawerHit } from './drawer';
import { prepareTiles } from './tiles';
import { KeyTile } from './keytile';
import { BLE_BACK, BLE_TOGGLE, WIFI_AP, WIFI_BACK, WIFI_DISCONNECT, WIFI_NEXT, WIFI_PREV, WIFI_SCAN,
  FILE_BACK, FILE_PREV, FILE_NEXT, FILE_ROW, fileHit, fileRows, fileGeometry, marqueeOffset,
  bleBackRect, bleHit, bleToggleRect, inside, wifiGeometry, wifiHitTest, wifiPageCount, wifiRowCount } from './panels';

const readDeck = (): Deck => bridge().config();
const readSettings = (): Settings => JSON.parse(bridge().settings());
const number = (n: number) => n < 10 ? '0' + n : String(n);
const equalSettings = (a: Settings, b: Settings) => a.brightness === b.brightness && a.msc === b.msc && a.busy === b.busy && a.message === b.message &&
  a.activeKey===b.activeKey && a.filesRevision===b.filesRevision && a.filesScanning===b.filesScanning &&
  a.view === b.view && a.ble.state === b.ble.state && a.ble.enabled === b.ble.enabled && a.ble.reports === b.ble.reports && a.ble.errors === b.ble.errors &&
  a.wifi.revision === b.wifi.revision;
const img = (x: number, y: number, size: number) => box([x,y,size,size]);

function Caption(p: { rect: Rect; value: string; font?: string; color?: number; align?: 'end'|'center' }) {
  return <View class={p.align === 'end' ? 'flex-col justify-center items-end overflow-hidden' :
    p.align === 'center' ? 'flex-col justify-center items-center overflow-hidden' : 'flex-col justify-center items-start overflow-hidden'} style={box(p.rect)}>
    <Text class={p.font ?? 'text-base'} style={{textColor:p.color ?? text}}>{p.value}</Text>
  </View>;
}

const basename=(key:string)=>key.slice(key.lastIndexOf('/')+1);
// The baked text-sm slot (14px regular) measures the same glyphs that Text paints.
function ScrollingName(p:{rect:Rect; value:string; color:number; end?:boolean}) {
  const width=createMemo(()=>Math.ceil(getOps().measureText(p.value,1))+2);
  const [offset,setOffset]=createSignal(0);
  let epoch=0;
  createEffect(()=>{p.value; p.rect[2]; epoch=bridge().nowMs(); setOffset(0);});
  onFrame(()=>{const extra=width()-p.rect[2]; if(extra>0) setOffset(marqueeOffset(extra,bridge().nowMs()-epoch));});
  return <View class="overflow-hidden" style={box(p.rect)}>
    <Caption rect={[width()>p.rect[2]?-offset():0,0,Math.max(width(),p.rect[2]),p.rect[3]]}
      align={p.end&&width()<=p.rect[2]?'end':undefined} font="text-sm" color={p.color} value={p.value}/>
  </View>;
}

export default function App() {
  const first = readDeck();
  const catalogue = first.pages.map((_,i) => i === first.page ? first : {...first,...bridge().config(i)});
  const tiles=prepareTiles(catalogue.length ? catalogue : [first]);
  const themes=first.pages.map((page,i)=>family(page,i));
  const [deck, setDeck] = createSignal(first);
  const [bits, setBits] = createSignal(bridge().state());
  const [pressed, setPressed] = createSignal(NONE);
  const isPressed = createSelector(pressed);
  const [settings, setSettings] = createSignal(readSettings(), { equals: equalSettings });
  const [brightness, setBrightness] = createSignal(settings().brightness);
  const [position, setPosition] = createSignal(deck().page);
  const [filePage,setFilePage]=createSignal(0);
  const fileCount=()=>settings().filesScanning || settings().filesError ? 0 : settings().fileCount;
  const filePages=()=>Math.max(1,Math.ceil(fileCount()/fileRows(first.height)));
  let fileDown=NONE, fileRevision=0;
  createEffect(()=>{ if(settings().view!==3 || settings().filesScanning) setFilePage(0); });
  const pickerHit=(x:number,y:number)=>fileHit(first,x,y,filePage(),fileCount());
  const [wifiPage, setWifiPage] = createSignal(0);
  const [selectedAp, setSelectedAp] = createSignal(NONE);
  const [password, setPassword] = createSignal('');
  const [wifiInputError, setWifiInputError] = createSignal('');
  const osk = createOsk({
    value: password, setValue: setPassword, maxLength: 63, closeOnCommit: false,
    onCommit: value => {
      const index = selectedAp();
      if (index < 0) { osk.close(); return; }
      const err = bridge().wifiConnect(index,value);
      if (err !== 0) { setWifiInputError('密码无效或该网络暂不支持'); return; }
      setSelectedAp(NONE); setWifiInputError(''); setPassword(''); osk.close(); setSettings(readSettings());
    },
    onClose: () => { setSelectedAp(NONE); setWifiInputError(''); setPassword(''); },
  });
  const wifiRows = () => wifiRowCount(deck().height);
  const wifiPages = () => wifiPageCount(settings().wifi.aps.length, deck().height);
  const wifiBackRect = () => wifiGeometry(deck()).back;
  const wifiScanRect = () => wifiGeometry(deck()).scan;
  const wifiPrevRect = () => wifiGeometry(deck()).prev;
  const wifiNextRect = () => wifiGeometry(deck()).next;
  const wifiDisconnectRect = () => wifiGeometry(deck()).disconnect;
  const wifiApRect = (row: number) => wifiGeometry(deck()).ap(row);
  const wifiHit = (x: number, y: number) => wifiHitTest(deck(), x, y, wifiPage(), settings().wifi.aps.length, settings().wifi.connected);
  const openAp = (index: number) => {
    const ap=settings().wifi.aps[index];
    if (!ap || osk.isOpen()) return;
    setWifiInputError(''); setSelectedAp(index); setPassword('');
    if (ap.auth===0) {
      const err=bridge().wifiConnect(index,'');
      if (err!==0) setWifiInputError('该网络暂不支持');
      setSelectedAp(NONE);
    } else osk.open();
  };
  createEffect(()=>{ settings().wifi.revision; setWifiPage(p=>Math.min(p,wifiPages()-1)); });
  let target = position(), velocity = 0, origin = position(), dragging = false, vertical = false, wheelDown = false;
  let generation = 0, poll = 0, lastMotion = 0;
  const count = () => first.pages.length;
  const pitch = first.wheelPitch, radius = wheelRadius(count(), first.wheelSlots);
  const panel = () => (bits() & SETTINGS_BIT) !== 0;
  const drawerOpen = () => (bits() & (1 << 30)) !== 0;
  const [sheet,setSheet]=createSignal(0);
  const drawer = createMemo(()=>drawerLayout(deck(),sheet()));
  let modalContact=false, modalDown=NONE, modalGen=0;
  // While the panel travels, only its stationary title bar accepts a tap.
  const modalHit=(x:number,y:number)=>drawerHit(deck(),sheet(),x,y,drawerOpen() && bridge().drawerSettled());
  const current = () => first.pages[deck().page];
  const theme = createMemo(() => themes[deck().page] ?? family('',0));
  const center = () => first.width / 2;
  const sync = (next=bridge().state()) => {
    const previous = bits();
    if (statePage(next) !== statePage(previous)) {
      const d = catalogue[statePage(next)] ?? first;
      setDeck(d);
      target = nearestTurn(position(), d.page, d.pages.length);
      lastMotion = bridge().nowMs();
    }
    if ((next ^ previous) & SETTINGS_BIT) {
      setSettings(readSettings()); setBrightness(bridge().brightness()); setPressed(NONE);
    }
    setBits(next);
  };
  const stopWheel = () => { lastMotion = bridge().nowMs(); wheelDown = dragging = vertical = false; setPressed(NONE); };
  const cancelWheel = () => { bridge().touch(2, 0, 0); target = nearestTurn(position(), deck().page, count()); stopWheel(); };
  createGesture({
    onDown(c) {
      const x = Math.round(c.x), y = Math.round(c.y);
      modalContact=!panel() && (drawerOpen() || y<deck().cell[1] || !bridge().drawerSettled());
      if(modalContact) {
        wheelDown=false; modalGen=deck().generation; modalDown=modalHit(x,y); setPressed(modalDown);
        if(modalDown>=ITEM) bridge().drawerPaint(sheet(),modalDown-ITEM); return;
      }
      if(panel() && settings().view===3) {
        fileRevision=settings().filesRevision; fileDown=pickerHit(x,y); setPressed(fileDown); return;
      }
      const code = panel() ? settings().view === 1 ? bleHit(deck(),x,y) : settings().view === 2 ? wifiHit(x,y) : bridge().settingsTouch(0,x,y) : bridge().touch(0,x,y);
      setPressed(code);
      wheelDown = !panel() && code === WHEEL; dragging = vertical = false;
      if (wheelDown) { origin = position(); velocity = 0; generation = deck().generation; }
      if (panel() && code === SLIDER) setBrightness(bridge().brightness());
    },
    onMove(c) {
      const x = Math.round(c.x), y = Math.round(c.y);
      if(modalContact) { if(modalHit(x,y)!==modalDown) {modalDown=NONE;setPressed(NONE);bridge().drawerPaint(sheet(),-1);} return; }
      if (panel()) {
        if (settings().view===3) {if(pickerHit(x,y)!==fileDown) {fileDown=NONE;setPressed(NONE);} }
        else if (settings().view === 1) setPressed(bleHit(deck(),x,y));
        else if (settings().view === 2) setPressed(wifiHit(x,y));
        else {
          bridge().settingsTouch(3,x,y);
          if (pressed() === SLIDER) setBrightness(bridge().brightness());
        }
      } else if (wheelDown) {
        if (!dragging && Math.abs(c.dy) > 12 && Math.abs(c.dy) > Math.abs(c.dx)) vertical = true;
        if (!vertical && Math.abs(c.dx) > 7) dragging = true;
        if (dragging && count() > 1) setPosition(origin - c.dx / pitch);
      } else setPressed(bridge().touch(3,x,y));
    },
    onUp(c) { batch(()=>{
      const x = Math.round(c.x), y = Math.round(c.y);
      if(modalContact) {
        modalContact=false;
        if(modalDown===modalHit(x,y)) {
          if(modalDown===HEADER && !drawerOpen()) {
            const i=first.navigation.targets.indexOf(deck().page);
            setSheet(Math.max(0,Math.floor(i/drawer().capacity))); bridge().drawer(-2,modalGen);
          } else if(modalDown===HEADER || modalDown===SHADE) bridge().drawer(-1,modalGen);
          else if(modalDown===PREV) setSheet(v=>Math.max(0,v-1));
          else if(modalDown===NEXT) setSheet(v=>Math.min(drawer().sheets-1,v+1));
          else if(modalDown>=ITEM) bridge().drawer(modalDown-ITEM,modalGen);
        }
        bridge().drawerPaint(sheet(),-1); setPressed(NONE); sync(); return;
      }
      if (panel()) {
        if(settings().view===3) {
          const code=pickerHit(x,y);
          if(code===fileDown && code===FILE_BACK) bridge().settingsBack();
          else if(code===fileDown && fileRevision===settings().filesRevision) {
            if(code===FILE_PREV) setFilePage(p=>Math.max(0,p-1));
            else if(code===FILE_NEXT) setFilePage(p=>Math.min(filePages()-1,p+1));
            else if(code>=FILE_ROW) bridge().chooseFile(code-FILE_ROW,fileRevision);
          }
          fileDown=NONE;
        } else if (settings().view === 1) {
          const code = bleHit(deck(),x,y);
          if (code === pressed() && code === BLE_BACK) bridge().settingsBack();
          else if (code === pressed() && code === BLE_TOGGLE) bridge().bleSetActive(!settings().ble.enabled);
        } else if (settings().view === 2) {
          const code=wifiHit(x,y);
          if (code===pressed() && code===WIFI_BACK) bridge().settingsBack();
          else if (code===pressed() && code===WIFI_SCAN) { setWifiInputError(''); bridge().wifiScan(); }
          else if (code===pressed() && code===WIFI_PREV) setWifiPage(p=>Math.max(0,p-1));
          else if (code===pressed() && code===WIFI_NEXT) setWifiPage(p=>Math.min(wifiPages()-1,p+1));
          else if (code===pressed() && code===WIFI_DISCONNECT) bridge().wifiDisconnect();
          else if (code===pressed() && code>=WIFI_AP) openAp(code-WIFI_AP);
        } else bridge().settingsTouch(1,x,y);
        setSettings(readSettings()); setBrightness(bridge().brightness());
      } else if (wheelDown) {
        const r = deck().wheel;
        if (vertical || !count() || y < r[1]-14 || y >= r[1]+r[3]+14) { cancelWheel(); return; }
        let wanted = release(position(), c.dx, c.vx, pitch);
        if (!dragging) {
          const u = (x-center()) / pitch + position();
          wanted = Math.round(u);
          if (!inside(r,x,y) || Math.abs(u-wanted)*pitch > 29 || radius + 1 - Math.abs(wanted-position()) < 0.2 || !slots(position(),count(),radius).includes(wanted)) {
            cancelWheel(); return;
          }
        }
        if (bridge().selectPage(wrap(wanted,count()),generation)) {
          sync(); target = count() > 1 ? wanted : 0;
          velocity = dragging ? clamp(-c.vx/pitch,-9,9) : 0;
          stopWheel();
        } else cancelWheel();
      } else bridge().touch(1,x,y);
      setPressed(NONE); sync();
    }); },
    onCancel() {
      fileDown=NONE;
      if(modalContact) {modalContact=false; setPressed(NONE); bridge().drawerPaint(sheet(),-1); return;}
      if (panel()) {
        if (settings().view === 0) bridge().settingsTouch(2,0,0);
      } else if (wheelDown) cancelWheel();
      else bridge().touch(2,0,0);
      setPressed(NONE);
    },
  });
  onFrame(() => {
    const state=bridge().state();
    if (state !== bits()) sync(state);
    if (!wheelDown && (position() !== target || velocity !== 0)) {
      const now = bridge().nowMs();
      const [x,v] = spring(position(),velocity,target,(now-lastMotion)/1000);
      lastMotion = now;
      velocity = v; setPosition(x);
    }
    if (panel() && ++poll % 12 === 0) { const s=readSettings(); setSettings(s); setBrightness(s.brightness); }
  });

  const tilePage=createMemo(()=>tiles[deck().page]);
  // Texture handles belong to the runtime, not to Home. Opening settings
  // unmounts Home; only a config reload creates a fresh runtime/catalogue.
  const pageTextures = new Map<string, number | undefined>();
  const Wheel = () => {
    // The page catalogue and viewport are immutable for the life of this guest.
    const r = first.wheel, n = count();
    const slots = Array.from({length:n < 2 ? n : 2*radius+2},(_,i)=>i);
    const pages = first.pages;
    const bound = slots.map(()=>-1);
    const nodes: number[] = [], faces = slots.map(()=>createSignal(''));
    const letters = slots.map(()=>createSignal('')), letterColors = slots.map(()=>createSignal(muted));
    const custom: (number|undefined)[] = pages.map(()=>undefined);
    const fallback = (page: PageInfo) => (page.id.charAt(0) || '?').toUpperCase();
    let batch: JumpBatch | undefined;
    function paint(pos:number) {
      for (const slot of slots) {
        const turn=poolTurn(slot,pos,n,radius), d=turn-pos, dist=Math.abs(d), selected=dist<0.55;
        const pageIndex=wrap(turn,n), identity=2*pageIndex+Number(selected);
        if (bound[slot]!==identity) {
          bound[slot]=identity;
          const page=pages[pageIndex], t=themes[pageIndex];
          const image=page.iconMode==='image' ? custom[pageIndex]!==undefined ? page.iconPath : ''
            : page.iconMode==='default'&&t.builtin ? t.faces[selected?1:0] : '';
          const letter=page.iconMode==='ascii'?page.iconValue:image?'':fallback(page);
          faces[slot][1](image); letters[slot][1](letter);
          if(letter) letterColors[slot][1](selected?t.accent:muted);
        }
        // Keep the off-edge quad at one alpha step (visually absent) instead
        // of removing an opcode and invalidating the entire draw list.
        const at=clamp(d, -radius-1, radius+1);
        const k=slot*4;
        batch!.set(k,Math.round(at*pitch));
        batch!.set(k+1,Math.round(Math.min(dist,2)));
        batch!.set(k+2,Math.round(54-7*Math.min(dist,2.5))/64);
        batch!.set(k+3,Math.max(1/255,Math.min(1,1+radius-dist)));
      }
      batch!.commit();
    }
    onMount(()=>{
      for (let i=0;i<pages.length;i++) {
        const path=pages[i].iconPath;
        if (pages[i].iconMode!=='image') continue;
        if (!pageTextures.has(path)) {
          const bitmap=bridge().icon(path);
          let handle: number | undefined;
          if (bitmap) {
            const h=getOps().uploadTexture(new Uint8Array(bitmap.rgba),bitmap.width,bitmap.height,3);
            if (h >= 0) { registerTexture(path,h); handle=h; }
          }
          pageTextures.set(path,handle); // failed icons keep the letter fallback until reload
        }
        custom[i]=pageTextures.get(path);
      }
      const props=['translateX','translateY','scale','opacity'] as const;
      batch=createJumpBatch(nodes.flatMap(id=>props.map(prop=>[id,prop] as const)));
      paint(position());
    });
    createEffect(()=>{const pos=position(); if(batch) paint(pos);});
    return <View class="overflow-hidden" style={box(r)}>
      <For each={slots}>{slot=><View class="flex-col justify-center items-center" ref={node=>{nodes[slot]=node.id;}} style={box([r[2]/2-32,r[3]/2-33,64,64])}>
        <Image src={faces[slot][0]()} style={box([0,0,64,64])}/>
        <Text class="text-2xl" style={{textColor:letterColors[slot][0]()}}>{letters[slot][0]()}</Text>
      </View>}</For>
      <View style={{...box([r[2]/2-7,r[3]-5,14,3]),bgColor:theme().accent,radius:1.5}}/>
    </View>;
  };
  const NavButton = (p: {rect: Rect; code: number; icon: string; enabled?: boolean}) =>
    <View class="items-center justify-center" style={{...box(p.rect),bgColor:isPressed(p.code)?theme().tint:ink,radius:12}}>
      <Image src={p.icon} style={{width:30,height:30,opacity:p.enabled===false?0.3:1}}/>
    </View>;
  const Home = () => {
    const head=createMemo(()=>Math.max(24,deck().cell[1]-12));
    return <View class="w-full h-full" style={{bgColor:ink}}>
      <View style={{...box([0,0,first.width,deck().cell[1]-2]),bgColor:well}}/>
      <View style={{...box([12,Math.max(5,head()/2-11),4,23]),bgColor:theme().accent,radius:2}}/>
      <Caption rect={[24,1,first.width-220,head()+2]} value={fit(current()?.title??'快捷键',first.width-220,24)} font="text-2xl"/>
      <Caption rect={[first.width-210,1,155,head()+2]} align="end" font="text-sm" color={bits()&ERROR_BIT?theme().accent:muted}
        value={bits()&ERROR_BIT?'配置未更新':bits()&MSC_BIT?'读卡器':bits()&USB_BIT?'USB 已连接':'USB 未连接'}/>
      <Caption rect={[first.width-46,0,42,deck().cell[1]-2]} align="center" color={theme().accent} value="▼"/>
      <Index each={tilePage().slots}>{(slot,i)=><KeyTile slot={slot()} face={()=>tilePage().faces[i]} theme={theme} down={()=>isPressed(slot().code)}/>}</Index>
      <View style={{...box([10,first.gear[1]-5,first.width-20,1]),bgColor:line}}/>
      <Caption rect={first.counter} value={`${number(count()?deck().page+1:0)} / ${number(count())}`} font="text-sm" color={muted} align="center"/>
      <NavButton rect={first.back} code={HISTORY_BACK} icon={art.left} enabled={!!(bits()&CAN_BACK_BIT)}/>
      <Wheel/>
      <NavButton rect={first.forward} code={HISTORY_FORWARD} icon={art.right} enabled={!!(bits()&CAN_FORWARD_BIT)}/>
      <NavButton rect={first.gear} code={GEAR} icon={art.settings}/>
    </View>;
  };
  const SettingsScreen = () => {
    const rect=(id:number)=>deck().controls[id];
    const track=()=>deck().track, slider=()=>rect(SLIDER);
    const actions=[MSC,SAVE,LOAD,BLE,WIFI,CLOSE];
    const icons:Record<number,string>={[MSC]:art.card,[SAVE]:art.save,[LOAD]:art.load,[BLE]:art.bluetooth,[WIFI]:art.wifi,[CLOSE]:art.left};
    const titles:Record<number,string>={[SAVE]:'配置保存',[LOAD]:'配置读取',[BLE]:'蓝牙输入',[WIFI]:'双频 Wi-Fi',[CLOSE]:'返回'};
    return <View class="w-full h-full" style={{bgColor:ink}}>
      <Caption rect={[18,6,180,45]} value="设置" font="text-2xl"/>
      <View style={{...box(slider()),bgColor:card,radius:14}}/>
      <Image src={art.sun} style={img(slider()[0]+18,slider()[1]+10,25)}/>
      <Caption rect={[slider()[0]+50,slider()[1]+6,150,32]} value="屏幕亮度" font="text-lg"/>
      <Caption rect={[deck().width-118,slider()[1]+6,86,32]} value={brightness()+'%'} align="end" color={theme().accent}/>
      <View style={{...box(track()),bgColor:line,radius:4}}/>
      <View style={{...box([track()[0],track()[1],Math.max(4,(brightness()-10)*track()[2]/90),track()[3]]),bgColor:theme().accent,radius:4}}/>
      <View style={{...box([track()[0]-6+(brightness()-10)*track()[2]/90,track()[1]-3,14,14]),bgColor:text,radius:7}}/>
      <For each={actions}>{id=>{
        const r=()=>rect(id), off=()=>id!==CLOSE && (settings().busy && id!==MSC || settings().msc && (id===SAVE || id===LOAD));
        return <View class="overflow-hidden" style={{...box(r()),bgColor:pressed()===id?theme().tint:card,radius:14,borderWidth:1,borderColor:line}}>
          <Image src={icons[id]} style={img(16,(r()[3]-28)/2,28)}/>
          <Caption rect={[54,0,id===SAVE||id===LOAD?79:r()[2]-70,r()[3]]} value={id===MSC?(settings().msc?'退出读卡器':'读卡器'):titles[id]} font="text-lg" color={off()?dim:text}/>
          <Show when={id===SAVE||id===LOAD}><ScrollingName rect={[139,0,r()[2]-152,r()[3]]} end color={off()?dim:theme().accent}
            value={settings().activeKey?basename(settings().activeKey):'default_macropad.yaml（内置）'}/></Show>
          <Show when={id===MSC}><Caption rect={[r()[2]-135,0,115,r()[3]]} align="end" color={theme().accent} font="text-sm" value={settings().busy?'切换中':settings().msc?'已开启':'已关闭'}/></Show>
          <Show when={id===BLE}><Caption rect={[r()[2]-135,0,115,r()[3]]} align="end" color={theme().accent} font="text-sm" value={settings().ble.enabled?settings().ble.state===3?'已连接':'已开启':'已关闭'}/></Show>
          <Show when={id===WIFI}><Caption rect={[r()[2]-135,0,115,r()[3]]} align="end" color={theme().accent} font="text-sm" value={settings().wifi.connected?'已连接':settings().wifi.scanning?'扫描中':'Wi-Fi'}/></Show>
        </View>;
      }}</For>
      <Caption rect={[14,deck().height-40,deck().width-28,32]} value={settings().message} font="text-sm" color={muted}/>
    </View>;
  };
  const WifiScreen = () => {
    const wifiStatus=()=>{
      const w=settings().wifi;
      if (wifiInputError()) return wifiInputError();
      if (w.scanning) return w.started?'正在扫描附近的 2.4G / 5G 网络':'正在初始化无线驱动，请稍候';
      if (w.state===4) return `正在连接 ${w.ssid}`;
      if (w.connected) return `${w.ssid} · ${w.ip}`;
      if (w.state===6) return `操作失败${w.reason?`（代码 ${w.reason}）`:''}，请重试`;
      return w.aps.length?`找到 ${w.aps.length} 个网络`:'点击扫描查找附近网络';
    };
    const visibleAps=()=>settings().wifi.aps.slice(wifiPage()*wifiRows(),(wifiPage()+1)*wifiRows());
    const keyboardHeight=()=>oskHeight('primary','dark','staggered',32);
    return <View class="w-full h-full" style={{bgColor:ink}}>
      <View style={{...box(wifiBackRect()),bgColor:pressed()===WIFI_BACK?theme().tint:card,radius:12}}><Image src={art.left} style={img(10,8,28)}/></View>
      <Caption rect={[72,8,180,44]} value="双频 Wi-Fi" font="text-2xl"/>
      <View style={{...box(wifiScanRect()),bgColor:pressed()===WIFI_SCAN?theme().accent:theme().tint,radius:12,borderWidth:1,borderColor:line}}>
        <Caption rect={[0,0,wifiScanRect()[2],wifiScanRect()[3]]} value={settings().wifi.scanning?'扫描中':'扫描'} align="center" font="text-lg"/>
      </View>
      <Caption rect={[18,55,deck().width-36,32]} value={fit(wifiStatus(),deck().width-36,16)} font="text-sm" color={settings().wifi.state===6?theme().accent:muted}/>
      <View style={{...box([14,87,deck().width-28,1]),bgColor:line}}/>
      <Index each={visibleAps()}>{(ap,row)=>{
        const index=()=>wifiPage()*wifiRows()+row, active=()=>settings().wifi.connected && settings().wifi.ssid===ap().ssid && settings().wifi.channel===ap().channel;
        const r=()=>wifiApRect(row), down=()=>pressed()===WIFI_AP+index();
        return <View style={{...box(r()),bgColor:down()?theme().tint:card,radius:14,borderWidth:1,borderColor:active()?theme().accent:line}}>
          <View style={{...box([12,12,58,34]),bgColor:ap().channel>14?theme().tint:well,radius:9}}/>
          <Caption rect={[12,12,58,34]} value={ap().channel>14?'5G':'2.4G'} align="center" font="text-sm" color={ap().channel>14?theme().accent:text}/>
          <Caption rect={[82,3,r()[2]-245,30]} value={fit(ap().ssid,r()[2]-245,18)} font="text-lg" color={active()?theme().accent:text}/>
          <Caption rect={[82,31,r()[2]-245,22]} value={`CH ${ap().channel} · ${ap().rssi} dBm`} font="text-xs" color={muted}/>
          <Caption rect={[r()[2]-126,8,108,40]} value={active()?'已连接':ap().auth===0?'开放':'加密'} align="end" font="text-sm" color={active()?theme().accent:muted}/>
        </View>;
      }}</Index>
      <Show when={!settings().wifi.aps.length && !settings().wifi.scanning}>
        <View style={{...box([14,104,deck().width-28,100]),bgColor:well,radius:16}}/>
        <Caption rect={[24,104,deck().width-48,100]} value={settings().wifi.started?'暂无结果，请重新扫描':'无线功能将在首次扫描时启用'} align="center" font="text-lg" color={muted}/>
      </Show>
      <View style={{...box(wifiPrevRect()),bgColor:pressed()===WIFI_PREV?theme().tint:card,radius:12}}><Image src={art.left} style={img(12,12,28)}/></View>
      <View style={{...box(wifiNextRect()),bgColor:pressed()===WIFI_NEXT?theme().tint:card,radius:12}}><Image src={art.right} style={img(12,12,28)}/></View>
      <Caption rect={[140,deck().height-62,Math.min(170,deck().width-(settings().wifi.connected?320:150)),44]} value={`${wifiPage()+1} / ${wifiPages()} · 共 ${settings().wifi.aps.length} 个`} font="text-sm" color={muted}/>
      <Show when={settings().wifi.connected}><View style={{...box(wifiDisconnectRect()),bgColor:pressed()===WIFI_DISCONNECT?theme().tint:card,radius:12,borderWidth:1,borderColor:line}}>
        <Caption rect={[0,0,wifiDisconnectRect()[2],wifiDisconnectRect()[3]]} value="断开连接" align="center" font="text-lg"/>
      </View></Show>
      <Show when={osk.isOpen()}>
        <View style={{...box([0,0,deck().width,deck().height]),bgColor:ink}}/>
        <View style={{...box([14,Math.max(52,deck().height-keyboardHeight()-116),deck().width-28,96]),bgColor:card,radius:16,borderWidth:1,borderColor:theme().accent}}/>
        <Caption rect={[28,Math.max(52,deck().height-keyboardHeight()-116)+8,deck().width-56,30]} value={settings().wifi.aps[selectedAp()]?.ssid ?? ''} font="text-lg"/>
        <Caption rect={[28,Math.max(52,deck().height-keyboardHeight()-116)+40,deck().width-56,30]} value={fit(password().length?'•'.repeat(password().length):'请输入 Wi-Fi 密码',deck().width-56,18)} font="text-lg" color={theme().accent}/>
        <Show when={wifiInputError()}><Caption rect={[28,Math.max(52,deck().height-keyboardHeight()-116)+68,deck().width-56,24]} value={wifiInputError()} font="text-xs" color={theme().accent}/></Show>
        <View style={{...box([0,deck().height-keyboardHeight(),deck().width,keyboardHeight()])}}><Osk osk={osk} theme="dark" layout="staggered" keyHeight={32}/></View>
      </Show>
    </View>;
  };
  const FilesScreen=()=>{
    const g=fileGeometry(first), rows=fileRows(first.height);
    const names=createMemo(()=>fileCount()?bridge().files(filePage()*rows,rows,settings().filesRevision):[]);
    return <View class="w-full h-full" style={{bgColor:ink}}>
      <View style={{...box(g.back),bgColor:pressed()===FILE_BACK?theme().tint:card,radius:12}}><Image src={art.left} style={img(10,8,28)}/></View>
      <Caption rect={[74,8,200,44]} value="选择配置" font="text-2xl"/>
      <Caption rect={[first.width-200,8,182,44]} align="end" value="/sdcard/configs/" font="text-sm" color={muted}/>
      <Index each={names()}>{(name,i)=>{
        const r=g.row(i), active=()=>name()===settings().activeKey;
        return <View style={{...box(r),bgColor:pressed()===FILE_ROW+filePage()*rows+i?theme().tint:card,radius:10,borderWidth:1,borderColor:active()?theme().accent:line}}>
          <Image src={art.load} style={img(12,11,28)}/>
          <ScrollingName rect={[52,0,r[2]-154,r[3]]} color={active()?theme().accent:text} value={basename(name())}/>
          <Caption rect={[r[2]-98,0,85,r[3]]} align="end" font="text-sm" color={muted}
            value={(active()?'✓ ':'')+(name().startsWith('configs/')?'configs/':'/')}/>
        </View>;
      }}</Index>
      <Show when={!names().length}><Caption rect={[20,95,first.width-40,82]} align="center" color={muted}
        value={settings().filesScanning?'正在读取':settings().filesError?'配置读取失败':'暂无 YAML 文件'}/></Show>
      <Image src={art.left} style={{...img(g.prev[0]+14,g.prev[1]+10,28),opacity:filePage()>0?1:0.3}}/>
      <Image src={art.right} style={{...img(g.next[0]+14,g.next[1]+10,28),opacity:filePage()+1<filePages()?1:0.3}}/>
      <Caption rect={[84,first.height-59,first.width-168,49]} align="center" font="text-sm" color={muted}
        value={(bits()&ERROR_BIT && settings().message==='配置读取失败'?'配置读取失败 · ':'')+`${filePage()+1} / ${filePages()} · 共 ${fileCount()} 个`}/>
    </View>;
  };
  const BleScreen = () => {
    const stateText=()=>['已关闭','正在启动','等待配对','已连接','启动失败'][settings().ble.state] ?? '未知';
    const toggle=()=>bleToggleRect(deck());
    return <View class="w-full h-full" style={{bgColor:ink}}>
      <View style={{...box(bleBackRect(deck())),bgColor:pressed()===BLE_BACK?theme().tint:card,radius:12}}>
        <Image src={art.left} style={img(10,8,28)}/>
      </View>
      <Caption rect={[72,8,220,44]} value="蓝牙输入" font="text-2xl"/>
      <Caption rect={[deck().width-170,12,150,36]} value={stateText()} align="end" font="text-lg" color={settings().ble.state===3?theme().accent:muted}/>
      <View style={{...box([14,66,deck().width-28,Math.min(280,deck().height-180)]),bgColor:card,radius:20,borderWidth:1,borderColor:line}}/>
      <View style={{...box([28,86,64,64]),bgColor:well,radius:18}}>
        <Image src={art.bluetooth} style={img(12,12,40)}/>
      </View>
      <Caption rect={[108,86,deck().width-144,42]} value={product.name} font="text-2xl"/>
      <Caption rect={[108,126,deck().width-144,32]} value="BLE HID · 键盘与媒体键" font="text-sm" color={muted}/>
      <Caption rect={[30,178,deck().width-60,34]} value={settings().ble.state===3?'主机已连接，可直接使用快捷键':`在电脑的蓝牙设置中选择 ${product.name}`} font="text-lg"/>
      <Caption rect={[30,218,deck().width-60,54]} value="连接后，快捷键会同时通过 USB 与蓝牙发送" font="text-sm" color={muted}/>
      <Caption rect={[30,282,deck().width-60,30]} value={`已发送 ${settings().ble.reports} 个报告 · 错误 ${settings().ble.errors}`} font="text-sm" color={dim}/>
      <Caption rect={[18,deck().height-134,deck().width-36,30]} value={settings().ble.state===4?'初始化失败，请查看串口日志':'首次启用需要加载无线固件，请稍候'} align="center" font="text-sm" color={settings().ble.state===4?theme().accent:muted}/>
      <View style={{...box(toggle()),bgColor:pressed()===BLE_TOGGLE?theme().accent:theme().tint,radius:16,borderWidth:1,borderColor:theme().accent}}>
        <Caption rect={[0,0,toggle()[2],toggle()[3]]} value={settings().ble.enabled?'关闭蓝牙':'启用并广播'} align="center" font="text-xl" color={pressed()===BLE_TOGGLE?ink:text}/>
      </View>
    </View>;
  };
  return <Show when={panel()} fallback={<Home/>}><Show when={settings().view===0} fallback={<Show when={settings().view===1} fallback={<Show when={settings().view===3} fallback={<WifiScreen/>}><FilesScreen/></Show>}><BleScreen/></Show>}><SettingsScreen/></Show></Show>;
}
