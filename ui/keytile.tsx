import { Show, createEffect, createMemo } from 'solid-js';
import { Image, Text, View } from '@pocketjs/framework/components';
import { getOps } from '@pocketjs/framework/host';
import { box, card, ink, line, muted, text, well } from './design';
import type { Face, Slot } from './tiles';

// One key cap, mounted once per grid slot and kept across page turns. A single effect
// pushes only the values that changed to the native nodes, instead of a memo, a Show and
// a style or text effect per field. A text swap inside a node with a definite width and
// height (box() gives both) is applied natively without relayout.
//
// PROP ids from contracts/spec/spec.ts; the framework does not export that table.
const PROP_BG = 64, PROP_OPACITY = 69, PROP_BORDER = 70, PROP_BORDER_W = 71, PROP_TEXT = 96;
// An empty run flips the node's layout structure; a space keeps it stable and draws nothing.
const BLANK = ' ';

type Mirror = { id: number; children: { id: number; text?: string }[] };
type Cell = { node?: Mirror; props: Record<number, number>; text: string; textId: number };
export type TileTheme = { accent: number; tint: number };

const cell = (): Cell => ({ props: {}, text: BLANK, textId: 0 });
// A remounted node starts blank and unstyled, so earlier writes no longer count.
const attach = (c: Cell) => (node: Mirror) => { c.node = node; c.props = {}; c.text = BLANK; c.textId = 0; };

function setNum(c: Cell, prop: number, value: number) {
  if (!c.node || c.props[prop] === value) return;
  getOps().setProp(c.node.id, prop, value);
  c.props[prop] = value;
}

function setLine(c: Cell, value: string) {
  if (!c.node || c.text === value) return;
  const id = c.textId || (c.textId = c.node.children.find(t => t.text !== undefined)?.id ?? 0);
  if (!id) return;
  getOps().replaceText(id, value);
  c.text = value;
}

export function KeyTile(p: { slot: Slot; face: () => Face | undefined; theme: () => TileTheme; down: () => boolean }) {
  const icon = createMemo(() => p.face()?.icon ?? '');
  const base = cell(), blank = cell(), name = cell(), hint = cell();
  const onBase = attach(base), onBlank = attach(blank), onName = attach(name), onHint = attach(hint);
  createEffect(() => {
    const face = p.face(), theme = p.theme(), down = p.down(), has = face !== undefined;
    const highlight = face?.highlight;
    setNum(base, PROP_BG, !has ? well : down ? theme.accent : highlight ? theme.tint : card);
    setNum(base, PROP_BORDER, highlight ? theme.accent : line);
    setNum(base, PROP_BORDER_W, has ? 1 : 0);
    setNum(blank, PROP_OPACITY, has ? 0 : 1);
    setNum(name, PROP_TEXT, down ? ink : text);
    setLine(name, face?.label || BLANK);
    setNum(hint, PROP_TEXT, down ? ink : highlight ? theme.accent : muted);
    setLine(hint, face?.binding || BLANK);
  });
  return <View nodeRef={onBase} style={{...box(p.slot.rect),radius:p.slot.tight?8:14}}>
    <View nodeRef={onBlank} style={{...box(p.slot.emptyRect),bgColor:line,radius:1}}/>
    <Show when={!p.slot.tight}><Image src={icon()} style={box(p.slot.iconRect)}/></Show>
    <Text class={p.slot.labelFont} nodeRef={onName} style={box(p.slot.labelRect)}>{' '}</Text>
    <Show when={!p.slot.tight}><Text class="text-sm" nodeRef={onHint} style={box(p.slot.legendRect)}>{' '}</Text></Show>
  </View>;
}
