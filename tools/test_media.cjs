/* Run with node tools/test_media.cjs. No device or browser required. */
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const {join} = require('node:path');
const zlib = require('node:zlib');

const root = join(__dirname, '..');
const js = fs.readFileSync(join(root, 'web/app.js'), 'utf8');
const header = fs.readFileSync(join(root, 'web_assets.h'), 'utf8');
const bytes = header.match(/ASSET_2\[\] = \{([^}]+)\}/)[1].match(/\d+/g).map(Number);
assert.equal(zlib.gunzipSync(Buffer.from(bytes)).toString(), js);

const element = () => ({
  style: {}, children: [], append(...children) { this.children.push(...children); },
  replaceChildren(...children) { this.children = children; },
  close() { this.open = false; }, setAttribute() {}
});
const elements = new Map();
function get(id) {
  if (!elements.has(id)) elements.set(id, element());
  return elements.get(id);
}
let generation = 0, problem = 'USB hub detected', poll, lists = 0, uploadUrl;
const context = {
  document: {getElementById: get, createElement: element, createElementNS: element},
  addEventListener() {}, setInterval(cb) { poll = cb; }, setTimeout, clearTimeout,
  XMLHttpRequest: class {
    upload = {};
    open(method, url) { uploadUrl = url; }
    setRequestHeader() {}
    send() { this.status = 409; this.responseText = '{"error":"Drive changed"}'; this.onload(); }
  },
  async fetch(url) {
    let data = {generation, problem};
    if (url === '/api/state') data = {auth: true};
    if (url === '/api/status') data = {generation, mounted: !problem, storageError: problem,
      total: 1024, used: 256, free: 768, flash: 16777216, storage: 'USB drive'};
    if (url.startsWith('/api/list')) { ++lists; data = {items: []}; }
    return {ok: true, json: async () => data};
  }
};
vm.createContext(context);
vm.runInContext(js, context);
(async () => {
  await new Promise(setImmediate);
  assert.equal(get('usage').textContent, problem);
  assert.equal(lists, 0);
  problem = ''; generation = 1;
  await poll();
  assert.equal(lists, 1);
  assert.equal(get('bar').style.width, '25%');
  await poll();
  assert.equal(lists, 1);
  problem = 'Drive disconnected';
  await poll();
  assert.equal(get('upBtn').disabled, true);
  assert.equal(get('files').children.length, 0);
  problem = ''; generation = 2;
  await poll();
  assert.equal(lists, 2);
  assert.equal(get('upBtn').disabled, false);
  const result = await context.send({generation: 1, file: Buffer.from('test'), path: '/test'}, 0, false);
  assert.match(uploadUrl, /generation=1&/);
  assert.equal(result.status, 409);
  console.log('Embedded JS, hub wait, mount, capacity, disconnect, remount and stale upload checks passed.');
})().catch(error => { console.error(error); process.exitCode = 1; });
