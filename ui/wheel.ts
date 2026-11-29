// One unit is one page. The position stays unwrapped while the finger crosses page zero.
export const wrap = (index: number, count: number) => count ? ((index % count) + count) % count : 0;
export const clamp = (x: number, low: number, high: number) => Math.max(low, Math.min(high, x));
export function nearestTurn(position: number, page: number, count: number) {
  return count ? page + count * Math.round((position - page) / count) : 0;
}
export const wheelRadius = (count: number, visible: number) => Math.min((visible - 1) / 2, Math.ceil((count - 1) / 2));
export function slots(position: number, count: number, radius: number): number[] {
  if (count <= 1) return count ? [0] : [];
  // Even a two-page deck has a neighbour on either side. Keep both edge
  // entries mounted during a drag so one fades out as the other enters.
  const first = Math.floor(position) - radius, last = Math.ceil(position) + radius;
  return Array.from({length: last - first + 1}, (_, i) => first + i);
}
// Recycle a fixed pool: leaving from one side only rebinds that slot offscreen.
export function poolTurn(slot: number, position: number, count: number, radius: number) {
  if (count <= 1) return 0;
  const pool = 2*radius+2, first = Math.floor(position)-radius;
  return first + wrap(slot-first,pool);
}
export function release(position: number, dx: number, vx: number, pitch: number) {
  const lead = Math.abs(dx) < 12 ? 0 : clamp(-vx * 0.085 / pitch, -0.45, 0.45);
  return Math.round(position + lead);
}
// Exact critically damped step, in seconds. Re-targeting retains velocity;
// resting values never publish another repaint.
export function spring(x: number, v: number, target: number, dt: number): [number, number] {
  const t = clamp(dt, 0, 0.1), w = 25, d = x - target, q = v + w * d, e = Math.exp(-w * t);
  const next = target + (d + q * t) * e, speed = (v - w * q * t) * e;
  return Math.abs(next - target) < 0.003 && Math.abs(speed) < 0.06 ? [target, 0] : [next, speed];
}
