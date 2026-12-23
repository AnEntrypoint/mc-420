export function el(tag, attributes = {}, ...children) {
  const [name, ...classes] = tag.split('.');
  const node = document.createElement(name || 'div');
  if (classes.length) node.className = classes.join(' ');
  for (const [key, value] of Object.entries(attributes)) {
    if (value === null || value === undefined || value === false) continue;
    if (key.startsWith('on')) node.addEventListener(key.slice(2), value);
    else if (key === 'style') for (const [k, v] of Object.entries(value)) node.style.setProperty(k, v);
    else if (key in node && key !== 'list' && key !== 'role') node[key] = value;
    else node.setAttribute(key, value === true ? '' : value);
  }
  node.append(...children.flat().filter((c) => c !== null && c !== undefined && c !== false));
  return node;
}

export const setText = (node, text) => { if (node.textContent !== text) node.textContent = text; };
export const setFlag = (node, name, value) => { const text = String(value); if (node.dataset[name] !== text) node.dataset[name] = text; };

let toastTimer = 0;
export function dropHint() {
  const note = document.getElementById('toast');
  if (!note.querySelector('button')) note.hidden = true;
}
export function toast(text, action = null) {
  const box = document.getElementById('toast');
  box.replaceChildren(el('span', {}, text), action ? el('button.link', { onclick: () => { box.hidden = true; action.run(); } }, action.label) : '');
  box.hidden = false;
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => { box.hidden = true; }, action ? 7000 : 3500);
}
export const trouble = (e) => toast(e.message.charAt(0).toUpperCase() + e.message.slice(1));

export function sheet(title, build) {
  const dialog = el('dialog.sheet', { onclose: () => dialog.remove(), onclick: (e) => { if (e.target === dialog) dialog.close(); } });
  const close = () => dialog.close();
  dialog.append(el('div.sheet-body', {}, el('header.sheet-head', {}, el('h2', { tabIndex: -1, autofocus: true }, title), el('button.quiet', { onclick: close, ariaLabel: 'Close' }, 'Close')), build(close)));
  document.body.append(dialog);
  dialog.showModal();
  return dialog;
}

export const ask = (title, text, label, danger = false) => new Promise((answer) => {
  let said = false;
  const dialog = sheet(title, (close) => el('div', {}, el('p', {}, text), el('div.row.end', {},
    el('button', { onclick: close }, 'Cancel'), el('button.main' + (danger ? '.danger' : ''), { onclick: () => { said = true; close(); } }, label))));
  dialog.addEventListener('close', () => answer(said));
});

export const askText = (title, value, label) => new Promise((answer) => {
  let said = null;
  const dialog = sheet(title, (close) => {
    const input = el('input', { type: 'text', value, maxLength: 80, ariaLabel: title });
    return el('form', { onsubmit: (e) => { e.preventDefault(); said = input.value.trim(); close(); } }, input,
      el('div.row.end', {}, el('button', { type: 'button', onclick: close }, 'Cancel'), el('button.main', { type: 'submit' }, label)));
  });
  dialog.addEventListener('close', () => answer(said));
});

export function saveFile(name, text) {
  const link = el('a', { href: URL.createObjectURL(new Blob([text], { type: 'application/json' })), download: name });
  link.click();
  setTimeout(() => URL.revokeObjectURL(link.href), 1000);
}
export const pickFile = (accept, multiple = false) => new Promise((done) => {
  const input = el('input', { type: 'file', accept, multiple, onchange: () => done([...input.files]), oncancel: () => done([]) });
  input.click();
});

export const bytesText = (n) => (n >= 1e9 ? (n / 1e9).toFixed(1) + ' GB' : n >= 1e6 ? (n / 1e6).toFixed(n < 1e7 ? 1 : 0) + ' MB' : Math.max(1, Math.round(n / 1e3)) + ' kB');
