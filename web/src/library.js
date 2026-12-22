import { call, wire, on } from './wire.js';
import { holdable, loadPerformance, saveOnInstrument } from './surface.js';
import { undoAction } from './setup.js';
import { el, toast, trouble, askText, pickFile, bytesText, sheet } from './dom.js';

const RATE = 48000, LONGEST_S = 60;

async function download(kind, name) {
  el('a', { href: await call('ticket', { kind, name }), download: '' }).click();
}

export function toWav(samples) {
  const out = new DataView(new ArrayBuffer(44 + samples.length * 2)), text = (at, s) => [...s].forEach((c, i) => out.setUint8(at + i, c.charCodeAt(0)));
  text(0, 'RIFF'); out.setUint32(4, 36 + samples.length * 2, true); text(8, 'WAVEfmt '); out.setUint32(16, 16, true); out.setUint16(20, 1, true); out.setUint16(22, 1, true);
  out.setUint32(24, RATE, true); out.setUint32(28, RATE * 2, true); out.setUint16(32, 2, true); out.setUint16(34, 16, true); text(36, 'data'); out.setUint32(40, samples.length * 2, true);
  for (let i = 0; i < samples.length; i++) out.setInt16(44 + i * 2, Math.max(-1, Math.min(1, samples[i])) * 32767, true);
  return new Uint8Array(out.buffer);
}

async function decodeSample(file) {
  const heard = await new OfflineAudioContext(1, 1, RATE).decodeAudioData(await file.arrayBuffer());
  const context = new OfflineAudioContext(1, Math.max(1, Math.ceil(Math.min(heard.duration, LONGEST_S) * RATE)), RATE), source = new AudioBufferSourceNode(context, { buffer: heard });
  source.connect(context.destination);
  source.start();
  return (await context.startRendering()).getChannelData(0);
}

async function putSample(kit, slot, file) {
  toast('Preparing ' + file.name);
  const wav = toWav(await decodeSample(file)), name = file.name.replace(/\.[^.]+$/, '').slice(0, 40);
  const answer = await fetch(await call('ticket', { kind: 'sample', kit, slot, name }), { method: 'POST', body: wav });
  if (!answer.ok) throw new Error((await answer.text()).trim());
  toast(name + ' is in the kit. It plays after the sound restarts.', undoAction());
}

function kitSheet(kit) {
  sheet(kit.title + ' samples', (close) => el('div', {}, el('div.row', {},
    el('button', { onclick: async () => { close(); const title = await askText('Rename kit', kit.title, 'Rename'); if (title) call('kits.title', { kit: kit.kit, title }).then(() => toast('Renamed', undoAction())).catch(trouble); } }, 'Rename'),
    el('button', { onclick: () => download('kit', kit.kit).catch(trouble) }, 'Download'),
    kit.changed ? holdable(el('button.danger', {}, 'Back to factory'), 'bring the factory sounds back', () => { close(); call('kits.reset', { kit: kit.kit }).then(() => toast('Factory sounds are back. They play after the sound restarts.', undoAction())).catch(trouble); }) : null), el('p.hint', {}, 'Choose a pad to put your own sound on it, or drop files here to fill pads in order. Any audio file the browser can play will do.'),
    el('div.grid.c5.kit', {
      ondragover: (e) => e.preventDefault(),
      ondrop: async (e) => { e.preventDefault(); const files = [...e.dataTransfer.files], first = +(e.target.closest('[data-slot]')?.dataset.slot ?? 0); close(); try { for (let i = 0; i < files.length && first + i < 25; i++) await putSample(kit.kit, first + i, files[i]); } catch (x) { trouble(x); } },
    }, kit.slots.map((s, slot) => el('button.pad', { 'data-slot': slot, onclick: async () => { const [file] = await pickFile('audio/*'); if (file) { close(); putSample(kit.kit, slot, file).catch(trouble); } } }, el('span.pad-label', {}, s.name || (s.file || 'Empty').replace(/\.wav$/, '').replace(/^\d+-/, '').replaceAll('-', ' ')))))));
}

export function libraryView() {
  const performances = el('div'), kits = el('div'), recordings = el('div'), room = el('p.hint');
  const row = (p) => {
    const name = p.title || p.name;
    return el('li', {}, el('span', {}, name, el('small', {}, p.bpm.toFixed(1) + ' BPM, ' + p.loops + (p.loops === 1 ? ' loop, ' : ' loops, ') + bytesText(p.bytes))),
      p.button >= 0 ? holdable(el('button.main', {}, 'Load'), 'load ' + name, () => { toast('Loading ' + name); loadPerformance(p.button).catch(trouble); }) : null,
      el('button', { onclick: async () => { const title = await askText('Rename', name, 'Rename'); if (title) call('drive.title', { name: p.name, title }).then(() => toast('Renamed', undoAction())).catch(trouble); } }, 'Rename'),
      el('button', { onclick: () => download('performance', p.name).catch(trouble) }, 'Download'),
      holdable(el('button.danger', {}, 'Delete'), 'delete ' + name, () => call('drive.delete', { name: p.name }).then(() => toast('Deleted ' + name, undoAction())).catch(trouble)));
  };
  async function refresh() {
    if (!wire.paired) { performances.replaceChildren(el('div.empty', {}, el('p', {}, 'Pair this browser to see saved performances and kits.'), el('button.main', { onclick: () => document.dispatchEvent(new CustomEvent('needpair')) }, 'Pair this browser'))); kits.replaceChildren(); recordings.replaceChildren(); return; }
    const [drive, kitList] = await Promise.all([call('drive.list'), call('kits.list').catch(() => [])]);
    performances.replaceChildren(drive.performances.length ? el('ul.rows', {}, drive.performances.sort((a, b) => b.order - a.order).map(row)) : el('p.hint', {}, drive.mounted ? 'Nothing saved yet. Save keeps the loops, sampler and arrangements together.' : 'Plug in a USB drive to save performances.'));
    room.textContent = drive.mounted && drive.size ? bytesText(drive.free) + ' free of ' + bytesText(drive.size) + ' on the USB drive' : '';
    kits.replaceChildren(kitList.length ? el('div.choices', {}, kitList.map((k) => el('button', { onclick: () => kitSheet(k) }, k.title || k.kit, el('small', {}, k.changed ? 'With your samples' : 'Factory')))) : el('p.hint', {}, 'No drum kits were found.'));
    recordings.replaceChildren(drive.recordings.length ? el('ul.rows', {}, drive.recordings.sort((a, b) => b.changed - a.changed).map((r) => el('li', {}, el('span', {}, r.name, el('small', {}, bytesText(r.bytes))), el('button', { onclick: () => download('recording', r.name).catch(trouble) }, 'Download')))) : el('p.hint', {}, 'Turn on “Record everything to USB” in Setup to keep a rolling recording.'));
  }
  const again = () => refresh().catch(trouble);
  const stops = [on('drive', again), on('access', again)];
  again();
  return {
    node: el('section.page', {}, el('section', {}, el('header.section-head', {}, el('h2', {}, 'Performances'), el('button', { onclick: () => { if (wire.paired) saveOnInstrument().then(() => toast('Saving the performance')); } }, 'Save now')), performances, room),
      el('section', {}, el('h2', {}, 'Drum kits'), kits), el('section', {}, el('h2', {}, 'Recordings'), recordings)),
    stop: () => stops.forEach((s) => s()),
  };
}
