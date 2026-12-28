import { frame } from './link.js';
import { LOOPS, isOnEveryLoopPad, loopNote, opensHold, dialLabels, ledColour, ledBlinks } from './catalog.js';
import { press, release, pressable, notePad, sendDial } from './surface.js';
import { el, setFlag, setText } from './dom.js';
import { MOVE_POINTS, OFF, VOLUME_KINDS, canDraw, moveOf, paint, paintGhost, paintWayBack, signOf, signsReady, useSigns, volumesOf } from './pictures.js';
import { soundsInHand } from './shelf.js';
import { shiftIsDown, signOnPad } from './shift.js';
import { DIAL_COUNT, dialPlaces, stageRooms, tileAt } from './places.js';

const NOBODY = 0xFF, SMOOTH_MS = 45, GROWS_MS = 70, STAYS_LARGE_MS = 900, MINE_MS = 350, AWAY = 0.006, OFF_BELOW = 0.004, LIVE_INPUT = 20, FOOT = 0.09, DRAG_PX = 260;
const KEYS_SHOWN = 25, FIRST_KEY = 48, BLACK_KEYS = new Set([1, 3, 6, 8, 10]);
const clamp01 = (v) => Math.max(0, Math.min(1, v));
export const instrument = { holds: [], panels: [] };
export const instrumentReady = fetch('/panels.json').then((r) => r.json()).then((all) => Object.assign(instrument, all)).catch(() => instrument);

fetch('/signs.wasm').then((r) => r.arrayBuffer()).then(useSigns).catch(() => null);

export const heldNow = () => instrument.holds[frame.arrived ? frame.held() : NOBODY] ?? null;
export function panelNow() {
  const panel = instrument.panels.find((p) => p.profiles.includes(frame.surface())) ?? instrument.panels[0];
  return panel && { panel, view: panel.views.find((v) => v.page === frame.surfacePage()) ?? panel.views[0] };
}
const dialWorks = (dialIndex) => { const hold = heldNow(); if (hold) return frame.heldDial(dialIndex); const page = frame.dialPage(); return Boolean((page === 5 || page === 6) ? frame.synthDial(dialIndex) : dialLabels(page, frame.flag('pattern'))[dialIndex]); };

function keybed(place) {
  const whites = Array.from({ length: KEYS_SHOWN }, (_, i) => i).filter((i) => !BLACK_KEYS.has(i % 12)).length, wide = 100 / whites;
  let white = 0;
  const all = Array.from({ length: KEYS_SHOWN }, (_, i) => {
    const black = BLACK_KEYS.has(i % 12), node = el(black ? 'i.mirror-key.black' : 'i.mirror-key', { style: { left: (black ? white * wide - wide * 0.3 : white * wide) + '%', width: (black ? wide * 0.6 : wide) + '%' } });
    if (!black) white++;
    pressable(node, { start: () => press(FIRST_KEY + i, 100, 1), end: () => release(FIRST_KEY + i, 1) });
    return node;
  });
  const bed = el('div.mirror-keys', { style: place }, all);
  return { node: bed, frame() {
    const down = new Set();
    for (let note = 0; note < 128; note++) if (frame.keyDown(note)) down.add(((note - FIRST_KEY) % 24 + 24) % 24);
    all.forEach((node, i) => setFlag(node, 'pressed', down.has(i) || (i === 24 && frame.keyDown(FIRST_KEY + 24))));
    setFlag(bed, 'lent', shiftIsDown() || (heldNow() !== null && (heldNow().keys || frame.isTarget(LIVE_INPUT))));
  } };
}

function smallDial(dialIndex, shape, place) {
  const amount = el('i'), node = el('div.mirror-dial.' + shape, { style: place }, amount);
  let from = null;
  pressable(node, { start: (e) => { from = { y: e.clientY, value: frame.dial(dialIndex) }; }, move: (e) => sendDial(dialIndex, clamp01(from.value + (from.y - e.clientY) / DRAG_PX)), end: () => { from = null; } });
  return { node, frame() {
    setFlag(node, 'works', dialWorks(dialIndex));
    amount.style.transform = 'scaleY(' + frame.dial(dialIndex).toFixed(3) + ')';
  } };
}

function padOnPanel(note, shape, place) {
  const node = notePad(note, '');
  node.classList.add('mirror-pad', shape);
  for (const [key, value] of Object.entries(place)) node.style.setProperty(key, value);
  const door = instrument.holds.find((h) => !isOnEveryLoopPad(h) && opensHold(h, note));
  if (door) { node.classList.add('door'); node.style.setProperty('--door', door.colour); node.setAttribute('aria-label', door.name); }
  const loopIndex = Array.from({ length: LOOPS }, (_, i) => loopNote(i)).indexOf(note), filled = el('i.mirror-fill');
  if (loopIndex >= 0) node.prepend(filled);
  const sign = signOnPad(node, note);
  return { node, draw(beat) {
    if (loopIndex < 0) return;
    const loop = frame.loop(loopIndex), at = beat !== null && loop.content && loop.beats ? (((beat - loop.start) / loop.beats) % 1 + 1) % 1 : 0;
    filled.style.transform = 'scaleY(' + at.toFixed(3) + ')';
  }, frame() {
    setFlag(node, 'target', loopIndex >= 0 && frame.isTarget(loopIndex));
    setFlag(node, 'led', ledColour(frame.led(note)));
    setFlag(node, 'blink', ledBlinks(frame.led(note)));
    setFlag(node, 'pressed', frame.padDown(note));
    sign.frame();
  } };
}

function drawPanel(root, view) {
  const wide = Math.max(...view.controls.map(([x, , w]) => x + w)), high = Math.max(...view.controls.map(([, y, , h]) => y + h));
  const parts = view.controls.map(([x, y, w, h, shape, kind, number]) => {
    const place = { left: x / wide * 100 + '%', top: y / high * 100 + '%', width: w / wide * 100 + '%', height: h / high * 100 + '%' };
    if (kind === 'k') return keybed(place);
    if (kind === 'd') return smallDial(number, shape, place);
    if (kind === 'n') return padOnPanel(number, shape, place);
    return { node: el('i.mirror-idle.' + shape, { style: place }), frame() {} };
  });
  root.style.setProperty('--shape', wide / high);
  root.replaceChildren(el('div.mirror-panel', {}, parts.map((p) => p.node)));
  return parts;
}

export function mirrorBlock() {
  const root = el('div.mirror');
  let shown = null, parts = [];
  const update = () => {
    const now = panelNow();
    if (!now) return;
    if (now.view !== shown) { shown = now.view; parts = drawPanel(root, shown); }
    const hold = heldNow();
    setFlag(root, 'held', hold !== null);
    setFlag(root, 'door', hold === null && shiftIsDown());
    root.style.setProperty('--held', hold?.colour ?? 'var(--soft)');
    for (const part of parts) part.frame();
  };
  instrumentReady.then(update);
  return { node: root, frame: update, draw(beat) { if (frame.arrived) for (const part of parts) part.draw?.(beat); } };
}

const signed = (n) => (n > 0 ? '+' + n : n < 0 ? '−' + -n : '0');
export function holdStage() {
  const title = el('h2.hold-title'), canvas = el('canvas.hold-canvas'), shelf = soundsInHand(instrument), root = el('section.hold-stage', { hidden: true, ariaLive: 'polite' }, title, canvas, shelf.node);
  const ink = canvas.getContext('2d');
  const values = new Float32Array(DIAL_COUNT), targets = new Float32Array(DIAL_COUNT), growth = Array(DIAL_COUNT).fill(0), mineUntil = Array(DIAL_COUNT).fill(0), fingers = new Map();
  let turns = 0, touched = -1, hold = null, places = null, width = 0, height = 0, before = 0, moved = -1, movedAt = 0, painted = '';
  const sizes = new ResizeObserver(() => {
    const sharp = Math.min(2, devicePixelRatio || 1);
    width = canvas.clientWidth; height = canvas.clientHeight;
    canvas.width = Math.round(width * sharp); canvas.height = Math.round(height * sharp);
    ink.setTransform(sharp, 0, 0, sharp, 0, 0);
    places = null; painted = '';
  });
  sizes.observe(canvas);
  const grows = (i) => { touched = moved = i; movedAt = performance.now(); };
  const summed = () => hold.dials.every((d) => VOLUME_KINDS.includes(d.picture));
  const rooms = () => stageRooms(width, height, { loop: frame.heldLoop() >= 0, sum: summed() });
  const under = (e) => {
    const area = canvas.getBoundingClientRect(), x = e.clientX - area.left, y = e.clientY - area.top;
    if (!places) return -1;
    return targets.findIndex((_, i) => { const t = tileAt(places, i, growth, rooms().dials); return t && t.alpha > 0.5 && frame.heldDial(i) && x >= t.x && x < t.x + t.w && y >= t.y && y < t.y + t.h; });
  };
  pressable(canvas, {
    start(e) { const i = under(e); if (i >= 0) fingers.set(e.pointerId, { i, y: e.clientY, value: targets[i] }); },
    move(e) {
      const f = fingers.get(e.pointerId);
      if (!f) return;
      targets[f.i] = clamp01(f.value + (f.y - e.clientY) / DRAG_PX);
      mineUntil[f.i] = performance.now() + MINE_MS;
      grows(f.i);
      sendDial(f.i, targets[f.i]);
    },
    end(e) { fingers.delete(e.pointerId); },
  });
  function glide(now) {
    const step = Math.min(100, now - before), other = 1 - Math.exp(-step / GROWS_MS);
    before = now;
    if (moved >= 0 && now - movedAt > STAYS_LARGE_MS && !fingers.size) moved = -1;
    for (let i = 0; i < DIAL_COUNT; i++) {
      values[i] += (targets[i] - values[i]) * (1 - Math.exp(-step / SMOOTH_MS));
      if (Math.abs(targets[i] - values[i]) < 0.0004) values[i] = targets[i];
      growth[i] = moved >= 0 && i !== moved ? 0 : growth[i] + ((i === moved ? 1 : 0) - growth[i]) * other;
      if (growth[i] < 0.004) growth[i] = 0;
      if (growth[i] > 0.996) growth[i] = 1;
    }
  }
  const curveOf = (i) => Array.from({ length: MOVE_POINTS }, (_, p) => (frame.dialRepeats(i) ? frame.movePoint(i, p) : values[i]));
  function number(text, area, alpha) {
    const size = Math.max(16, Math.min(64, area.h * 0.2));
    ink.globalAlpha = alpha;
    ink.fillStyle = '#f4efff';
    ink.textAlign = 'right';
    ink.font = '700 ' + size + 'px system-ui, sans-serif';
    ink.fillText(text, area.x + area.w, area.y + area.h);
    ink.globalAlpha = 1;
  }
  function drawDial(i, area, alpha, inBeat) {
    const d = hold.dials[i];
    paint(ink, signOf(d.picture, values[i], inBeat), area, VOLUME_KINDS.includes(d.picture) && summed() && values[i] < OFF_BELOW ? OFF : hold.colour, alpha);
    if (hold.returns && Math.abs(values[i] - frame.dialRest(i)) > AWAY) paintGhost(ink, d.picture, frame.dialRest(i), area, alpha);
    if (d.steps) number(signed(Math.round(d.steps[0] + values[i] * (d.steps[1] - d.steps[0]))), area, alpha);
  }
  return {
    node: root,
    holding: () => hold,
    frame() {
      const now = heldNow();
      if (now !== hold) {
        hold = now;
        root.hidden = !hold;
        touched = moved = -1; growth.fill(0); painted = ''; turns = frame.handTurns();
        fingers.clear();
        if (hold) {
          root.style.setProperty('--door', hold.colour);
          for (let i = 0; i < DIAL_COUNT; i++) values[i] = targets[i] = frame.dial(i);
        }
        places = null;
      }
      if (hold) {
        const loop = frame.heldLoop(), chosen = shelf.frame(hold);
        setFlag(root, 'shelf', !shelf.node.hidden);
        setFlag(root, 'stays', frame.holdStays());
        setText(title, chosen || (loop >= 0 ? hold.name + ' ' + (loop + 1) : hold.name));
        for (let i = 0; i < DIAL_COUNT; i++) if (performance.now() > mineUntil[i]) targets[i] = frame.dial(i);
        if (turns !== frame.handTurns()) { turns = frame.handTurns(); if (frame.heldDial(frame.turnedDial())) grows(frame.turnedDial()); }
      }
      return now !== root.shownHold && ((root.shownHold = now), true);
    },
    draw(beat) {
      if (!hold || !width || !height || !signsReady()) { before = performance.now(); return; }
      places ??= dialPlaces(panelNow()?.view, width);
      glide(performance.now());
      const loop = frame.heldLoop() >= 0 ? frame.loop(frame.heldLoop()) : null, sum = summed(), inBeat = beat === null ? 0 : beat - Math.floor(beat);
      const place = loop?.beats && beat !== null ? (((beat - loop.start) / loop.beats) % 1 + 1) % 1 : 0, bar = beat === null ? 0 : (beat / 4 % 1 + 1) % 1;
      const pace = loop || sum ? Math.round((sum ? bar : place) * width) + ':' + Math.round(place * width) : Math.floor(inBeat * 20);
      const state = [values.join(), growth.join(), pace, frame.heldDials(), frame.dialsRepeating(), ...Array.from({ length: DIAL_COUNT }, (_, i) => frame.dialRest(i).toFixed(3))].join('|');
      if (state === painted) return;
      painted = state;
      const grownAt = growth.findIndex((g) => g > 0), grown = grownAt < 0 ? 0 : growth[grownAt];
      const room = stageRooms(width, height, { loop: loop !== null, sum, foot: hold.returns && !loop ? FOOT : 0, follows: hold.dials[grownAt]?.follows === true });
      ink.clearRect(0, 0, width, height);
      if (sum && grown < 1) paint(ink, volumesOf([...values], bar), room.sum, hold.colour, 1 - grown);
      for (let i = 0; i < DIAL_COUNT; i++) {
        const t = tileAt(places, i, growth, i === grownAt ? { ...room.dials, y: room.dials.y * (1 - grown), h: room.dials.h + (room.grown.h - room.dials.h) * grown } : room.dials);
        if (!t || t.alpha < 0.02) continue;
        if (!frame.heldDial(i) || !canDraw(hold.dials[i].picture)) { ink.globalAlpha = t.alpha; ink.fillStyle = '#2a2836'; ink.fillRect(t.x + t.w / 2 - 6, t.y + t.h / 2 - 1, 12, 2); ink.globalAlpha = 1; continue; }
        const pad = Math.min(12, t.w * 0.08) * (1 - growth[i]), square = Math.min(t.h - pad * 2, (t.w - pad * 2) * (1.15 + (1 - growth[i]) * 0.45));
        drawDial(i, { x: t.x + pad, y: t.y + (t.h - square) / 2, w: t.w - pad * 2, h: square }, t.alpha, inBeat);
      }
      if (hold.returns && !loop && grownAt >= 0) paintWayBack(ink, values[grownAt], frame.dialRest(grownAt), { x: 0, y: height * (1 - FOOT * 0.8), w: width, h: height * FOOT * 0.7 }, hold.colour, grown);
      const shownMove = grownAt >= 0 ? grownAt : touched >= 0 ? touched : targets.findIndex((_, i) => frame.dialRepeats(i));
      if (loop && shownMove >= 0 && !hold.dials[shownMove].follows && (!sum || grown > 0)) paint(ink, moveOf(curveOf(shownMove), place), room.curve, hold.colour, sum ? grown : 1);
    },
    looks: () => ({ hold: hold?.name ?? null, moved, values: [...values], growth: [...growth] }),
    stop() { sizes.disconnect(); },
  };
}
