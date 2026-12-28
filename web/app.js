'use strict';
const CHUNK = 32768; // must not exceed MAX_CHUNK in config.h
const $ = id => document.getElementById(id);
const el = (tag, props = {}, ...kids) => { const e = Object.assign(document.createElement(tag), props); e.append(...kids); return e; };
const enc = encodeURIComponent;
let cwd = '/', items = [], setup = false, grid = false, jobs = [], busy = false;
try { grid = localStorage.getItem('view') === 'grid'; } catch {}

const join = (d, n) => (d === '/' ? '' : d) + '/' + n;
const size = n => { const u = ['B', 'KB', 'MB', 'GB', 'TB']; let i = 0; while (n >= 1024 && i < 4) { n /= 1024; i++; } return (i ? n.toFixed(1) : n) + ' ' + u[i]; };
const ext = n => n.includes('.') ? n.split('.').pop().toLowerCase() : '';
const kind = i => i.d ? 'Folder' : ext(i.n) ? ext(i.n).toUpperCase().slice(0, 6) + ' file' : 'File';
const fileUrl = (p, dl) => `/api/file?path=${enc(p)}${dl ? '&dl=1' : ''}`;

function toast(msg) {
  const t = $('toast'); t.textContent = msg; t.hidden = false;
  clearTimeout(t.timer); t.timer = setTimeout(() => t.hidden = true, 4000);
}
async function api(url, form) {
  const opt = form ? { method: 'POST', headers: { 'X-NAS': '1', 'Content-Type': 'application/x-www-form-urlencoded' }, body: new URLSearchParams(form).toString() } : {};
  let r;
  try { r = await fetch(url, opt); } catch { throw new Error('Cannot reach the device'); }
  const data = await r.json().catch(() => ({}));
  if (r.status === 401 && url !== '/api/login') showGate();
  if (!r.ok) throw new Error(data.error || 'Request failed (' + r.status + ')');
  return data;
}

function showGate() {
  $('app').hidden = true; $('gate').hidden = false; $('dlg').close();
  for (const id of ['codeL', 'ssidL', 'wpassL']) $(id).hidden = !setup;
  $('gateHint').textContent = setup ? 'First run: create an admin password (8 or more characters). The setup code is shown in the serial monitor.' : '';
  $('gate').querySelector('.primary').textContent = setup ? 'Finish setup' : 'Sign in';
}
$('gate').onsubmit = async e => {
  e.preventDefault();
  $('gateErr').textContent = '';
  try {
    await api(setup ? '/api/setup' : '/api/login', Object.fromEntries(new FormData(e.target)));
    setup = false; e.target.reset(); showApp();
  } catch (x) { $('gateErr').textContent = x.message; }
};
function showApp() { $('gate').hidden = true; $('app').hidden = false; refresh(); }

let generation = 0, mediaProblem = '', checkingMedia = false;
function unavailable(message) {
  mediaProblem = message;
  $('usage').textContent = message;
  $('bar').style.width = '0%';
  items = [];
  $('files').replaceChildren();
  $('upBtn').disabled = $('dirBtn').disabled = true;
}
setInterval(async () => {
  if (checkingMedia || document.hidden || $('app').hidden || $('dlg').open) return;
  checkingMedia = true;
  try {
    const s = await api('/api/media');
    if (s.problem) {
      if (s.problem !== mediaProblem) unavailable(s.problem);
    } else if (s.generation !== generation || mediaProblem) {
      if ($('dlg').open) return;
      cwd = '/';
      await refresh();
    }
  } catch { /* The next check retries after a temporary network outage. */ }
  finally { checkingMedia = false; }
}, 4000);
async function status() {
  const s = await api('/api/status');
  generation = s.generation || 0;
  const pct = s.total ? s.used / s.total * 100 : 0;
  $('bar').style.width = pct + '%';
  $('bar').className = pct > 90 ? 'full' : '';
  $('usage').textContent = s.mounted ? `${size(s.used)} used of ${size(s.total)}. ${size(s.free)} free.` : (s.storageError || 'Storage is not mounted.');
  $('device').textContent = `${s.storage}. Flash chip ${size(s.flash)}. Address ${s.ip}.`;
  return s.mounted;
}
async function refresh() {
  const dir = cwd;
  try {
    if (!await status()) {
      unavailable($('usage').textContent);
      return;
    }
    mediaProblem = '';
    $('upBtn').disabled = $('dirBtn').disabled = false;
    const d = await api('/api/list?path=' + enc(dir));
    if (dir !== cwd) return;
    items = d.items.sort((a, b) => b.d - a.d || a.n.localeCompare(b.n));
    render();
  } catch (x) {
    if (x.message === 'Folder not found' && cwd !== '/') { cwd = '/'; return refresh(); }
    toast(x.message);
  }
}

function icon(i) {
  const ns = 'http://www.w3.org/2000/svg', s = document.createElementNS(ns, 'svg');
  s.setAttribute('viewBox', '0 0 24 24');
  const path = d => { const p = document.createElementNS(ns, 'path'); p.setAttribute('d', d); s.append(p); };
  if (i.d) { s.setAttribute('class', 'folder'); path('M3 6h6l2 2h10v11H3z'); return s; }
  path('M6 2h8l5 5v15H6zM14 2v5h5');
  const e = ext(i.n);
  if (['jpg', 'jpeg', 'png', 'gif', 'webp', 'bmp', 'svg'].includes(e)) path('M8 18l3-4 2 2 2-3 2 5z');
  else if (['mp4', 'mkv', 'mov', 'webm'].includes(e)) path('M10 11l5 3-5 3z');
  else if (['mp3', 'wav', 'ogg', 'm4a', 'flac'].includes(e)) path('M10 17v-5l5-1v5M10 17h-1M15 16h-1');
  else if (['zip', 'rar', '7z', 'gz', 'tar'].includes(e)) path('M10 9h2M12 11h-2M10 13h2M12 15h-2');
  else path('M9 12h7M9 15h7M9 18h4');
  return s;
}

function render() {
  const nav = $('crumbs'); nav.replaceChildren();
  let acc = '/';
  const crumb = (label, p) => nav.append(el('button', { textContent: label, onclick: () => go(p) }));
  crumb('My files', '/');
  for (const part of cwd.split('/').filter(Boolean)) { acc = join(acc, part); nav.append(el('span', { textContent: '/' })); crumb(part, acc); }
  $('viewBtn').textContent = grid ? 'List view' : 'Grid view';
  const box = $('files'); box.className = grid ? 'grid' : 'list'; box.replaceChildren();
  if (!items.length) { box.className = ''; box.append(el('p', { className: 'empty', textContent: 'This folder is empty. Drop files here or choose Upload files.' })); }
  for (const i of items) {
    const p = join(cwd, i.n);
    const open = el('button', { className: 'open', title: i.n, onclick: () => i.d ? go(p) : window.open(fileUrl(p), '_blank', 'noopener') },
      icon(i), el('span', { className: 'name', textContent: i.n }),
      el('span', { className: 'meta type', textContent: kind(i) }), el('span', { className: 'meta', textContent: i.d ? '' : size(i.s) }));
    const more = el('button', { className: 'more', textContent: '\u22EE', ariaLabel: 'Actions for ' + i.n, onclick: () => actions(i, p) });
    box.append(el('div', { className: 'item' }, open, more));
  }
}
function go(p) { cwd = p; items = []; render(); refresh(); }

// One dialog for prompts, confirmations and menus. Resolves to values, or null.
function dialog(title, fields = [], ok = 'OK', extra = [], danger = false) {
  return new Promise(done => {
    const d = $('dlg'); let result = null;
    const inputs = fields.map(f => el('input', { name: f.name, value: f.value || '', type: f.type || 'text', required: !f.optional }));
    const actionsRow = el('div', { className: 'actions' }, el('button', { type: 'button', textContent: 'Cancel', onclick: () => d.close() }));
    if (ok) actionsRow.append(el('button', { className: danger ? 'danger' : 'primary', textContent: ok }));
    const form = el('form', {}, el('h2', { textContent: title }),
      ...fields.map((f, n) => el('label', {}, f.label, inputs[n])),
      ...extra.map(([label, value, cls]) => el('button', { type: 'button', textContent: label, className: cls || '', onclick: () => { result = value; d.close(); } })),
      actionsRow);
    form.onsubmit = e => { e.preventDefault(); result = Object.fromEntries(new FormData(form)); d.close(); };
    d.replaceChildren(form);
    d.onclose = () => done(result);
    d.showModal();
  });
}
async function op(form) {
  try { await api('/api/fileop?generation=' + generation, form); } catch (x) { toast(x.message); }
  refresh();
}
async function actions(i, p) {
  const menu = [['Rename', 'rename'], ['Move', 'move'], ['Delete', 'delete', 'danger']];
  if (!i.d) menu.unshift(['Download', 'download']);
  const a = await dialog(i.n, [], '', menu);
  // let the close event finish before reusing the dialog
  await new Promise(r => setTimeout(r));
  if (a === 'download') el('a', { href: fileUrl(p, true), download: i.n }).click();
  if (a === 'rename') {
    const v = await dialog('Rename', [{ name: 'n', label: 'New name', value: i.n }], 'Rename');
    if (v && v.n !== i.n) { if (v.n.includes('/')) toast('A name cannot contain /'); else op({ op: 'rename', path: p, to: join(cwd, v.n) }); }
  }
  if (a === 'move') {
    const v = await dialog('Move ' + i.n, [{ name: 'to', label: 'Destination folder, for example /Photos (/ is the top level)', value: cwd }], 'Move');
    if (v) { const to = '/' + v.to.split('/').filter(Boolean).join('/'); if (to !== cwd) op({ op: 'rename', path: p, to: join(to, i.n) }); }
  }
  if (a === 'delete') {
    if (await dialog(`Delete ${i.n}${i.d ? ' and everything inside it' : ''}? This cannot be undone.`, [], 'Delete', [], true)) op({ op: 'delete', path: p });
  }
}

/* ---------- uploads ---------- */
function addFiles(list) {
  if (mediaProblem) return toast(mediaProblem);
  for (const file of list) {
    const job = { file, generation, path: join(cwd, file.name), cancelled: false };
    job.label = el('span', { className: 'meta', textContent: 'Waiting' });
    job.prog = el('i');
    job.btn = el('button', { textContent: 'Cancel', onclick: () => {
      if (job.done) return job.row.remove();
      job.cancelled = true; job.xhr?.abort();
      if (jobs.includes(job)) { jobs.splice(jobs.indexOf(job), 1); job.row.remove(); }
    } });
    job.row = el('div', { className: 'job' }, el('div', {}, el('span', { className: 'name', textContent: file.name }), job.btn),
      el('div', {}, el('span', { className: 'meta', textContent: `${kind({ n: file.name })}, ${size(file.size)}` }), job.label),
      el('div', { className: 'meter' }));
    job.row.lastChild.append(job.prog);
    $('queue').append(job.row);
    jobs.push(job);
  }
  pump();
}
async function pump() {
  if (busy) return;
  busy = true;
  while (jobs.length) {
    const job = jobs.shift();
    try {
      await upload(job);
      job.label.textContent = 'Done'; job.btn.textContent = 'Dismiss';
      setTimeout(() => job.row.remove(), 2500);
    } catch (x) {
      if (job.cancelled || x.message !== 'Sign in again') api('/api/cancel?generation=' + job.generation + '&path=' + enc(job.path), {}).catch(() => {});
      if (job.cancelled) job.row.remove();
      else { job.label.textContent = x.message; job.label.className = 'err'; job.btn.textContent = 'Dismiss'; }
    }
    job.done = true;
    refresh();
  }
  busy = false;
}
function send(job, offset, overwrite) {
  return new Promise((resolve, reject) => {
    const x = job.xhr = new XMLHttpRequest();
    x.open('POST', `/api/upload?generation=${job.generation}&path=${enc(job.path)}&offset=${offset}&size=${job.file.size}${overwrite ? '&overwrite=1' : ''}`);
    x.setRequestHeader('X-NAS', '1');
    x.timeout = 60000;
    x.upload.onprogress = e => progress(job, offset + e.loaded);
    x.onload = () => { let d = {}; try { d = JSON.parse(x.responseText); } catch {} resolve({ status: x.status, ...d }); };
    x.onerror = x.ontimeout = x.onabort = () => reject(new Error('Connection lost'));
    x.send(job.file.slice(offset, offset + CHUNK));
  });
}
function progress(job, n) {
  const p = job.file.size ? Math.min(100, n / job.file.size * 100) : 100;
  job.prog.style.width = p + '%';
  job.label.textContent = Math.floor(p) + '%';
}
async function upload(job) {
  let offset = 0, overwrite = false, errors = 0;
  do {
    if (job.cancelled) throw new Error('Cancelled');
    let r;
    try { r = await send(job, offset, overwrite); }
    catch (x) {
      if (job.cancelled || ++errors > 5) throw x;
      job.label.textContent = 'Retrying';
      await new Promise(res => setTimeout(res, errors * 2000));
      continue; // the server replies with its real offset if it differs
    }
    if (r.status === 200) { offset = r.received; errors = 0; progress(job, offset); if (!job.file.size) return; }
    else if (r.error === 'offset' && ++errors <= 8) offset = r.offset;
    else if (r.error === 'exists') {
      if (!await dialog(`${job.file.name} already exists. Replace it?`, [], 'Replace')) { job.cancelled = true; throw new Error('Skipped'); }
      overwrite = true;
    } else {
      if (r.status === 401) showGate();
      throw new Error(r.error || 'Upload failed');
    }
  } while (offset < job.file.size || (!job.file.size));
}

$('upBtn').onclick = () => $('picker').click();
$('picker').onchange = e => { addFiles(e.target.files); e.target.value = ''; };
$('dirBtn').onclick = async () => {
  const v = await dialog('New folder', [{ name: 'n', label: 'Folder name' }], 'Create');
  if (v) { if (v.n.includes('/')) toast('A name cannot contain /'); else op({ op: 'mkdir', path: join(cwd, v.n) }); }
};
$('viewBtn').onclick = () => { grid = !grid; try { localStorage.setItem('view', grid ? 'grid' : 'list'); } catch {} render(); };
$('outBtn').onclick = async () => { try { await api('/api/logout', {}); showGate(); } catch (x) { toast(x.message); } };
$('wifiBtn').onclick = async () => {
  const v = await dialog('Wi-Fi settings', [{ name: 'ssid', label: 'Network name' }, { name: 'wpass', label: 'Password (empty for an open network)', type: 'password', optional: true }], 'Save and connect');
  if (v) try { await api('/api/wifi', v); toast('Saved. The device is reconnecting; its address may change.'); } catch (x) { toast(x.message); }
};
const hasFiles = e => e.dataTransfer?.types.includes('Files');
for (const type of ['dragenter', 'dragover', 'dragleave', 'drop']) addEventListener(type, e => {
  if (!hasFiles(e)) return;
  e.preventDefault();
  if ($('app').hidden) return;
  $('drop').hidden = type === 'drop' || (type === 'dragleave' && e.relatedTarget !== null);
  if (type === 'drop') addFiles([...e.dataTransfer.files].filter((f, i) => e.dataTransfer.items[i]?.webkitGetAsEntry?.()?.isDirectory !== true));
});
addEventListener('beforeunload', e => { if (busy) e.preventDefault(); });

api('/api/state').then(s => { setup = s.setup; s.auth ? showApp() : showGate(); }).catch(x => { showGate(); toast(x.message); });
