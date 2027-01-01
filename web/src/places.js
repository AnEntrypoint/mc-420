export const DIAL_COUNT = 8;

function withFreePlaces(places) {
  const isFree = ({ column, row }) => !places.at.some((p) => p && p.column === column && p.row === row);
  const free = Array.from({ length: places.columns * places.rows }, (_, i) => ({ column: i % places.columns, row: Math.floor(i / places.columns) })).filter(isFree);
  return { ...places, at: places.at.map((p) => p ?? free.shift() ?? null) };
}
export const dialPlaces = (view, width) => withFreePlaces(wiredPlaces(view, width));

function wiredPlaces(view, width) {
  const found = new Map();
  for (const [x, y, , , , kind, number] of view?.controls ?? []) if (kind === 'd' && !found.has(number)) found.set(number, { x, y });
  const inOrder = Array.from({ length: DIAL_COUNT }, (_, i) => ({ column: i % 4, row: i >> 2 }));
  if (found.size < 4) return { columns: 4, rows: 2, at: inOrder };
  const xs = [...new Set([...found.values()].map((p) => p.x))].sort((a, b) => a - b), ys = [...new Set([...found.values()].map((p) => p.y))].sort((a, b) => a - b);
  const oneRow = ys.length === 1 && xs.length > 4 && width / xs.length < 90;
  if (oneRow) return { columns: Math.ceil(xs.length / 2), rows: 2, at: Array.from({ length: DIAL_COUNT }, (_, i) => { const p = found.get(i), half = Math.ceil(xs.length / 2), at = p ? xs.indexOf(p.x) : -1; return p ? { column: at % half, row: Math.floor(at / half) } : null; }) };
  return { columns: xs.length, rows: ys.length, at: Array.from({ length: DIAL_COUNT }, (_, i) => { const p = found.get(i); return p ? { column: xs.indexOf(p.x), row: ys.indexOf(p.y) } : null; }) };
}

const between = (a, b, t) => a + (b - a) * t;
export function tileAt(places, dialIndex, growth, area) {
  const place = places.at[dialIndex];
  if (!place) return null;
  const mine = growth[dialIndex], w = area.w / places.columns, h = area.h / places.rows;
  return { x: between(area.x + place.column * w, area.x, mine), y: between(area.y + place.row * h, area.y, mine), w: between(w, area.w, mine), h: between(h, area.h, mine), alpha: mine > 0 ? 1 : 1 - Math.max(...growth) };
}

const LOOP_SHARE = 0.3, SUM_SHARE = 0.4, GROWN_SHARE = 0.66;
export function stageRooms(width, height, { loop, sum, foot = 0, follows = false }) {
  const under = loop ? height * LOOP_SHARE : 0, over = sum ? height * SUM_SHARE : 0, gap = Math.min(18, height * 0.04);
  const whole = { x: 0, y: 0, w: width, h: height };
  return {
    sum: { ...whole, h: over },
    dials: sum ? { ...whole, y: over + gap, h: height - over - gap } : { ...whole, h: height - under - (loop ? gap : 0) },
    curve: { ...whole, y: height - under, h: under },
    grown: { ...whole, h: loop && !follows ? height * GROWN_SHARE : height * (1 - foot) },
  };
}

export function heightsAtRest(blocks) {
  const loops = blocks.find((b) => b.id === 'loops'), mirror = blocks.find((b) => b.id === 'mirror');
  return blocks.map((b) => (!loops || !mirror ? b.h : b === mirror ? 0 : b.h === loops.h ? b.h + mirror.h : b.h));
}

export const heightsAtTheDoor = (blocks) => {
  const loops = blocks.find((b) => b.id === 'loops'), mirror = blocks.find((b) => b.id === 'mirror');
  return blocks.map((b) => (!loops || !mirror ? b.h : b === loops ? 0 : b === mirror ? b.h + loops.h : b.h));
};

const SHELF_COLUMNS = 4, SHELF_ROWS = 4;
export function shelfNow(shelf, held, family, chosen) {
  const isSound = held === shelf.soundHold;
  if (family < 0 || (!isSound && held !== shelf.kitHold)) return null;
  const places = isSound ? SHELF_COLUMNS * SHELF_ROWS : SHELF_COLUMNS, first = (isSound ? 0 : shelf.firstKit) + family * places;
  return { isSound, places, first, shelf: isSound ? Math.floor(family / shelf.families.length) : -1, families: isSound ? shelf.shelves[Math.floor(family / shelf.families.length)].families : shelf.families.map((f) => f.name), family: family % shelf.families.length, chosenPlace: chosen >= first && chosen < first + places ? chosen - first : -1 };
}
export const loopOfPlace = (place) => (SHELF_ROWS - Math.floor(place / SHELF_COLUMNS)) * SHELF_COLUMNS + place % SHELF_COLUMNS;

const LEAST_ROOM = 0.4;
export function roomFor(area, kept) {
  if (!kept.length) return area;
  const left = Math.min(...kept.map((k) => k.left)), right = Math.max(...kept.map((k) => k.right)), top = Math.min(...kept.map((k) => k.top)), bottom = Math.max(...kept.map((k) => k.bottom));
  const rooms = [{ ...area, bottom: top }, { ...area, top: bottom }, { ...area, right: left }, { ...area, left: right }];
  const size = (r) => (r.right - r.left) * (r.bottom - r.top), best = rooms.reduce((a, b) => (size(b) > size(a) ? b : a));
  return size(best) > size(area) * LEAST_ROOM ? best : area;
}
