// Actual old release discovery and the firmware-embedded updater; no network access.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const { execFileSync } = require('node:child_process');
const root = path.resolve(__dirname, '../..');
const { JSDOM, VirtualConsole } = require(path.join(root, '.tools/web-ui-tests/node_modules/jsdom'));
const handler = fs.readFileSync(path.join(root, 'data/web/js/otaUploadHandler.js'), 'utf8');
const html = fs.readFileSync(path.join(root, 'data/web/recovery.html'), 'utf8');
const tag = 'v2026.11.11.1';
const asset = (name, size) => ({ name, size, browser_download_url: `https://example.test/${tag}/${name}` });
const release = { tag_name: tag, html_url: `https://example.test/releases/${tag}`,
  assets: [asset('bridge-firmware.bin', 1024), asset('littlefs.bin', 2072576),
    asset('firmware.bin', 6208), asset('littlefs.bin.gz', 512)] };
const reply = data => ({ ok: true, status: 200, json: async () => data });
const settle = async () => { for (let i = 0; i < 8; ++i) await new Promise(setImmediate); };
const waitUntil = async predicate => {
  const deadline = Date.now() + 3000;
  while (!predicate() && Date.now() < deadline) await new Promise(resolve => setTimeout(resolve, 20));
  assert.equal(predicate(), true, 'restart confirmation did not finish');
};

async function oldDiscovery() {
  const old = execFileSync('git', ['show', '81f0683f31a45604436e27722a9d2ab363e46e6e:data/web/js/otaUploadHandler.js'],
    { cwd: root, encoding: 'utf8' });
  const context = vm.createContext({ console, window: { addEventListener() {} },
    apiFetch: async url => reply(url.endsWith('/version') ? { version: 'v2026.07.13.1' } : {}),
    fetch: async () => reply(release) });
  vm.runInContext(old, context);
  const client = vm.runInContext('otaUploadHandler()', context);
  await client.checkLatestRelease();
  assert.equal(client.updateAvailable, true);
  assert.equal(client.latestVersion, tag);
  assert.equal(client.latestAssets.firmware.name, 'firmware.bin');
  assert.equal(client.latestAssets.fs.name, 'littlefs.bin');
  console.log('PASS existing July updater discovers date tag and unchanged raw asset names');
}

async function page({ personal = false, offline = false } = {}) {
  const failures = [], requests = [];
  let boot = 1;
  const virtualConsole = new VirtualConsole();
  virtualConsole.on('jsdomError', error => failures.push(error.message));
  const dom = new JSDOM(html, { url: 'http://device.test/update.html', runScripts: 'outside-only', virtualConsole });
  const w = dom.window;
  w.File = File; w.Blob = Blob; w.FormData = FormData; w.AbortController = AbortController;
  w.SmallTvOta = { prepare: async file => ({ file, size: file.size, md5: '0'.repeat(32) }) };
  w.fetch = async (url, options) => {
    if (url.startsWith('https://api.github.com/')) {
      if (offline) throw new Error('offline');
      return reply(release);
    }
    if (url.endsWith('/version')) return reply({ version: 'v2026.07.13.1', profile: personal ? 'personal-wifi' : 'standard' });
    if (url.endsWith('/capabilities')) return reply({ protocol: 2, bootId: boot, capacityBytes: 1000000,
      filesystemBytes: 2072576, atomicFilesystem: true });
    if (url.endsWith('/health')) return reply({ boot_id: boot, filesystem_ready: true });
    return reply({ status: 'ok' });
  };
  w.XMLHttpRequest = class {
    constructor() { this.upload = {}; this.headers = {}; requests.push(this); }
    open(method, url) { this.method = method; this.url = url; }
    setRequestHeader(name, value) { this.headers[name] = value; }
    send(body) { this.body = body; }
    abort() { this.onabort?.(); }
    download(size) { this.status = 200; this.response = new Blob([new Uint8Array(size)]); this.onload(); }
    committed() { ++boot; this.status = 200; this.responseText = '{"status":"ok","rebootPending":true}'; this.onload(); }
  };
  w.eval(handler);
  const inline = [...w.document.scripts].find(script => !script.src).textContent;
  w.eval(inline);
  await settle();
  return { dom, failures, requests, get: id => w.document.getElementById(id) };
}

(async () => {
  await oldDiscovery();
  const p = await page();
  try {
    assert.match(p.get('release-state').textContent, /v2026\.11\.11/);
    assert.equal(p.get('release-firmware').disabled, false);
    p.get('release-firmware').click();
    assert.equal(p.requests[0].method, 'GET');
    assert.match(p.requests[0].url, /\/firmware\.bin$/);
    assert.equal(p.get('send').disabled, true);
    assert.equal(p.get('cancel').disabled, false);
    p.requests[0].download(6208); await settle();
    assert.equal(p.requests[1].url, '/api/v1/ota/fw');
    assert.equal(p.requests[1].headers['X-Update-Size'], '6208');
    p.requests[1].committed(); await settle();
    assert.equal(p.get('send').disabled, true); // The reboot poll has not run yet.
    await waitUntil(() => !p.get('send').disabled);
    assert.equal(p.get('send').disabled, false);
    p.get('release-fs').click();
    assert.match(p.requests[2].url, /\/littlefs\.bin\.gz$/);
    p.requests[2].download(512); await settle();
    assert.equal(p.requests[3].url, '/api/v1/ota/fs');
    p.requests[3].committed(); await settle();
    await waitUntil(() => !p.get('send').disabled);
    assert.equal(p.get('progress').value, 100);
    assert.deepEqual(p.failures, []);
    console.log('PASS embedded updater downloads firmware then gzip filesystem and confirms both restarts');
  } finally { p.dom.window.close(); }
  const personal = await page({ personal: true });
  try {
    assert.equal(personal.get('release-firmware').disabled, true);
    assert.equal(personal.get('release-fs').disabled, false);
    assert.match(personal.get('release-state').textContent, /개인용/);
    assert.deepEqual(personal.failures, []);
    console.log('PASS embedded updater preserves personal firmware protection');
  } finally { personal.dom.window.close(); }
  const offline = await page({ offline: true });
  try {
    assert.equal(offline.get('send').disabled, false);
    assert.equal(offline.get('file').disabled, false);
    assert.equal(offline.get('release-firmware').disabled, true);
    assert.deepEqual(offline.failures, []);
    console.log('PASS offline GitHub discovery leaves manual recovery available');
  } finally { offline.dom.window.close(); }
})().catch(error => { console.error(error); process.exitCode = 1; });
