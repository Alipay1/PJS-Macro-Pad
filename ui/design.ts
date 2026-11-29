import type { Key, PageInfo, Rect } from './bridge';

// All style colours passed to the PocketJS renderer are packed ABGR.
const color = (rgb: number) => (0xff000000 | (rgb & 255) << 16 | rgb & 0xff00 | rgb >>> 16) >>> 0;
export const ink = color(0x101918), card = color(0x202c2a), line = color(0x374640),
  well = color(0x182320), text = color(0xf0f3e6), muted = color(0xb4c1b7), dim = color(0x80968a);
const palette = [
  [0xc5e9a8, 0x344d38], [0xf2c595, 0x514034], [0xa9dbe4, 0x2d4950],
  [0xc7bbef, 0x443e55], [0xf0b5b0, 0x543b3b],
].map(([accent, tint]) => ({ accent: color(accent), tint: color(tint) }));
export const box = (r: Rect) => ({ posType: 1, insetL: r[0], insetT: r[1], width: r[2], height: r[3] });
export const art = {
  edit:'icons/edit.png', tools:'icons/tools.png', media:'icons/media.png', web:'icons/web.png', slides:'icons/slides.png',
  copy:'icons/copy.png', paste:'icons/paste.png', save:'icons/save.png', undo:'icons/undo.png', goto:'icons/goto.png',
  left:'icons/left.png', right:'icons/right.png', keyboard:'icons/keyboard.png', mute:'icons/mute.png',
  quieter:'icons/quieter.png', louder:'icons/louder.png', play:'icons/play.png', next:'icons/next.png', prev:'icons/prev.png',
  search:'icons/search.png', tab:'icons/tab.png', settings:'icons/settings.png', card:'icons/card.png', sun:'icons/sun.png',
  load:'icons/load.png', reload:'icons/reload.png', bluetooth:'icons/bluetooth.png', wifi:'icons/wifi.png',
};
const families = ['edit','tools','media','web','slides'] as const;
const faces = [
  ['icons/wheel-edit.png','icons/wheel-edit-on.png'], ['icons/wheel-tools.png','icons/wheel-tools-on.png'],
  ['icons/wheel-media.png','icons/wheel-media-on.png'], ['icons/wheel-web.png','icons/wheel-web-on.png'],
  ['icons/wheel-slides.png','icons/wheel-slides-on.png'],
];
const themes = families.map((name,i) => ({ ...palette[i], icon: art[name], faces: faces[i], builtin: true }));
const tinted = (rgb: number) => {
  const mix = (shift: number, base: number) => Math.round(((rgb >>> shift & 255) * 24 + base * 76) / 100);
  return color(mix(16, 0x10) << 16 | mix(8, 0x19) << 8 | mix(0, 0x18));
};
export function family(page: PageInfo | string, index: number) {
  const info = typeof page === 'string' ? undefined : page;
  const id = typeof page === 'string' ? page : page.id;
  const known = families.indexOf(id as typeof families[number]);
  const base = themes[known < 0 ? index % themes.length : known];
  const themed = known < 0 ? {...base,builtin:false} : base;
  return info && info.color >= 0 ? {...themed,accent:color(info.color),tint:tinted(info.color)} : themed;
}
const names: Record<string,string> = {
  LEFT_CTRL:'Ctrl', RIGHT_CTRL:'R-Ctrl', LEFT_ALT:'Alt', RIGHT_ALT:'R-Alt', LEFT_SHIFT:'Shift', RIGHT_SHIFT:'R-Shift',
  LEFT_GUI:'Win', RIGHT_GUI:'R-Win', LEFT:'←', RIGHT:'→', DOWN:'↓', UP:'↑', KP_ENTER:'Num Enter', ESCAPE:'Esc',
  SPACEBAR:'Space', SPACE:'Space', TAB:'Tab', ENTER:'Enter', BACKSPACE:'Bksp', HOME:'Home', END:'End',
  LEFTBRACE:'[',RIGHTBRACE:']',SEMICOLON:';',SLASH:'/',GRAVE:'`',EQUAL:'=',
  PAGEUP:'PgUp', PAGEDOWN:'PgDn', PLAY_PAUSE:'Play / Pause', PREV_TRACK:'Prev', NEXT_TRACK:'Next',
  VOLUME_DOWN:'Vol −', VOLUME_UP:'Vol +', MUTE:'Mute',
};
export function legend(key: Key) {
  if (key.kind === 'goto') return key.binding[0] === key.label ? '切换页面' : '→ ' + key.binding[0];
  const binding = key.binding.map(s => names[s] ?? s.replace(/_/g, ' ')).join('+');
  return key.kind === 'hold' ? '按住 · ' + binding : binding;
}
const marks: Record<string,keyof typeof art> = {
 'LEFT_CTRL,C':'copy','LEFT_CTRL,V':'paste','LEFT_CTRL,S':'save','LEFT_CTRL,Z':'undo','LEFT_CTRL,T':'tab',
 'LEFT_CTRL,LEFT_SHIFT,T':'undo','LEFT_CTRL,F':'search','LEFT_CTRL,L':'web','LEFT_ALT,LEFT':'left','LEFT_ALT,RIGHT':'right',
 LEFT:'left',RIGHT:'right',F5:'slides',PAGEUP:'prev',PAGEDOWN:'next',MUTE:'mute',PLAY_PAUSE:'play',PREV_TRACK:'prev',
 NEXT_TRACK:'next',VOLUME_DOWN:'quieter',VOLUME_UP:'louder',
};
export const keyIcon = (k: Key) => art[k.kind === 'goto' ? 'goto' : marks[k.binding.join(',')] ?? 'keyboard'];
export function fit(s: string, width: number, em: number) {
  let used = 0, prefix = '';
  for (const c of s) {
    const advance = c.charCodeAt(0) > 255 ? em : em * 0.61;
    if (used + advance > width) return prefix.length > 1 ? prefix.slice(0,-1) + '…' : '…';
    prefix += c; used += advance;
  }
  return s;
}
