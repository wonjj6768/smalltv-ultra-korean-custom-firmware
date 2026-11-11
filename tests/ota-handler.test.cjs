const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');

const source = fs.readFileSync(path.join(__dirname, '../data/web/js/otaUploadHandler.js'), 'utf8');
const tick = async () => { for (let i = 0; i < 4; ++i) await new Promise(setImmediate); };
const deferred = () => { let resolve, reject; const promise = new Promise((a, b) => { resolve = a; reject = b; }); return { promise, resolve, reject }; };
const file = new File([new Uint8Array(6208)], 'firmware.bin');
const reply = (data, status = 200) => ({ ok: status >= 200 && status < 300, status, json: async () => data });

function harness() {
  const requests = [], calls = [], timers = new Map(); let timerId = 0;
  const caps = { protocol: 2, bootId: 'old', capacityBytes: 1000000, filesystemBytes: 2072576, atomicFilesystem: true };
  const state = { caps, prepare: async image => ({ file: image, size: image.size, md5: '0'.repeat(32) }) };
  class FakeXHR {
    constructor() { this.upload = {}; this.headers = {}; this.aborted = false; requests.push(this); }
    open(method, url) { this.method = method; this.url = url; }
    setRequestHeader(key, value) { this.headers[key] = value; }
    send(body) { this.body = body; }
    abort() { this.aborted = true; this.onabort?.(); }
    respond(status, text) { this.status = status; this.responseText = text; this.onload?.(); }
    download(status, blob) { this.status = status; this.response = blob; this.onload?.(); }
  }
  const context = vm.createContext({
    console: { error() {} }, File, Blob, FormData, AbortController, XMLHttpRequest: FakeXHR,
    setTimeout: (fn, ms) => { timers.set(++timerId, { fn, ms }); return timerId; },
    clearTimeout: id => timers.delete(id),
    window: { addEventListener() {}, removeEventListener() {} },
    SmallTvOta: { prepare: (...args) => state.prepare(...args) },
    apiFetch: async (url, options) => {
      calls.push({ url, options });
      if (state.api) return state.api(url, options);
      if (url.endsWith('/capabilities')) return reply(state.caps);
      if (url.endsWith('/cancel')) return reply({ status: 'ok', message: 'No update is queued', rebootPending: false });
      if (url.endsWith('/health')) return reply({ boot_id: 'new', filesystem_ready: true });
      return reply({ version: 'v2026.11.11', profile: state.personal ? 'personal-wifi' : 'standard' });
    },
    fetch: async () => reply(state.release || { tag_name: 'v2026.11.12', html_url: 'https://example.test/release', assets: [] }),
  });
  vm.runInContext(source, context);
  const handler = vm.runInContext('otaUploadHandler()', context);
  handler.pause = async () => {};
  return { handler, requests, state, calls, timers };
}

let cases = 0;
async function test(name, action) {
  let timer;
  try {
    await Promise.race([action(), new Promise((_, reject) => { timer = setTimeout(() => reject(new Error('Test timed out: ' + name)), 2000); })]);
    ++cases; console.log('PASS OTA UI ' + name);
  } finally { clearTimeout(timer); }
}

(async () => {
  await test('awaits both the HTTP response and a changed boot id', async () => {
    const { handler: h, requests, timers } = harness();
    const reboot = deferred(); h.waitForRestart = () => reboot.promise;
    let settled = false; const upload = h.uploadBlob(file, '/api/v1/ota/fw').then(result => { settled = true; return result; });
    await tick(); assert.equal(requests.length, 1); assert.equal(settled, false); assert.equal(h.uploading, true);
    assert.equal(requests[0].headers['X-Update-Size'], '6208'); assert.equal(requests[0].timeout, 300000);
    requests[0].upload.onprogress({ lengthComputable: true, loaded: 100, total: 100 });
    assert.equal(h.progress, 95);
    requests[0].respond(200, JSON.stringify({ status: 'ok', rebootPending: true }));
    await tick(); assert.equal(settled, false); assert.equal(h.rebooting, true); assert.equal(h.progress, 100);
    assert.equal(await h.uploadBlob(file, '/api/v1/ota/fw'), false);
    reboot.resolve({ boot_id: 'new' }); assert.equal(await upload, true); assert.equal(h.rebooting, false); assert.equal(timers.size, 0);
  });
  for (const [status, body] of [[200, ''], [200, '<html>OK</html>'], [200, '{}'], [200, 'null'], [200, '[]'],
    [500, '{"status":"ok","rebootPending":true}'], [200, '{"status":"ok","rebootPending":false}']]) {
    await test('rejects unconfirmed response ' + status + ' ' + body, async () => {
      const { handler: h, requests } = harness(); const upload = h.uploadBlob(file, '/api/v1/ota/fw'); await tick();
      requests[0].respond(status, body); assert.equal(await upload, false); assert.equal(h.rebooting, false); assert.ok(h.progress < 100);
    });
  }
  for (const event of ['onerror', 'ontimeout', 'onabort']) {
    await test('releases transfer lock after ' + event, async () => {
      const { handler: h, requests } = harness(); const upload = h.uploadBlob(file, '/api/v1/ota/fw'); await tick();
      requests[0][event](); assert.equal(await upload, false); assert.equal(h.uploading, false);
    });
  }
  await test('does not treat an unavailable filesystem after reboot as success', async () => {
    const { handler: h, requests } = harness(); h.waitForRestart = async () => ({ boot_id: 'new', filesystem_ready: false });
    const upload = h.uploadBlob(file, '/api/v1/ota/fs'); await tick();
    requests[0].respond(200, '{"status":"ok","rebootPending":true}');
    assert.equal(await upload, false); assert.match(h.uploadMessage, /legacyupdate/);
  });
  await test('supports old firmware endpoint but refuses legacy filesystem replacement', async () => {
    const { handler: h, requests, state } = harness(); state.api = async url => url.endsWith('/capabilities') ? reply({}, 404) : reply({ boot_id: 'new' });
    const upload = h.uploadBlob(file, '/api/v1/ota/fw'); await tick(); requests[0].respond(200, '{"status":"Upload successful"}');
    assert.equal(await upload, true); assert.equal(await h.uploadBlob(file, '/api/v1/ota/fs'), false); assert.equal(requests.length, 1);
  });
  await test('refuses reboot pending, damaged files, and capabilities errors before transfer', async () => {
    const { handler: h, requests, state } = harness(); state.caps.rebootPending = true;
    assert.equal(await h.uploadBlob(file, '/api/v1/ota/fw'), false);
    state.caps.rebootPending = false; state.prepare = async () => { throw new Error('damaged'); };
    assert.equal(await h.uploadBlob(file, '/api/v1/ota/fw'), false);
    state.api = async () => reply({}, 500); assert.equal(await h.uploadBlob(file, '/api/v1/ota/fw'), false); assert.equal(requests.length, 0);
  });
  await test('cancels during image preparation without starting a transfer', async () => {
    const { handler: h, requests, state } = harness(); const prepared = deferred(); state.prepare = () => prepared.promise;
    const upload = h.uploadBlob(file, '/api/v1/ota/fw'); await tick(); await h.cancelUpload();
    prepared.resolve({ file, size: file.size, md5: '0'.repeat(32) }); assert.equal(await upload, false); assert.equal(requests.length, 0);
  });
  await test('keeps a lock until the device acknowledges cancellation', async () => {
    const { handler: h, requests, state } = harness(); const cancelled = deferred();
    state.api = async url => url.endsWith('/cancel') ? cancelled.promise : reply(state.caps);
    const upload = h.uploadBlob(file, '/api/v1/ota/fw'); await tick(); const cancel = h.cancelUpload(); await tick();
    assert.equal(await upload, false); assert.equal(await h.uploadBlob(file, '/api/v1/ota/fw'), false); assert.equal(requests.length, 1);
    cancelled.resolve(reply({ status: 'ok', message: 'Stopped', rebootPending: false })); await cancel;
    assert.equal(h.uploadMessage, 'Stopped'); assert.equal(h.uploading, false); assert.equal(h.cancelling, false);
  });
  await test('waits for reboot if cancellation reached an already committed update', async () => {
    const { handler: h, state } = harness(); const restart = deferred(); h.waitForRestart = () => restart.promise;
    state.api = async url => url.endsWith('/cancel') ? reply({ rebootPending: true }, 409) : reply(state.caps);
    const upload = h.uploadBlob(file, '/api/v1/ota/fw'); await tick(); const cancel = h.cancelUpload(); await tick(); await upload;
    assert.equal(h.rebooting, true); assert.equal(await h.uploadBlob(file, '/api/v1/ota/fw'), false);
    restart.resolve({ boot_id: 'new' }); await cancel; assert.match(h.uploadMessage, /Restart confirmed/); assert.equal(h.rebooting, false);
  });
  await test('keeps new job state when an old cancellation response fails late', async () => {
    const { handler: h, state } = harness(); const cancelled = deferred();
    state.api = async () => cancelled.promise; h.xhr = { abort() {} }; h.jobId = 5;
    const cancel = h.cancelUpload(); ++h.jobId; h.uploadMessage = 'new job'; h.uploading = true;
    cancelled.reject(new Error('late network error')); await cancel;
    assert.equal(h.uploadMessage, 'new job'); assert.equal(h.uploading, true);
  });
  await test('blocks shared firmware releases on a personal Wi-Fi build', async () => {
    const { handler: h, requests, state } = harness(); state.personal = true;
    state.release = { tag_name: 'v2026.11.12', assets: [{ name: 'firmware.bin' }, { name: 'littlefs.bin' }, { name: 'littlefs.bin.gz' }] };
    await h.checkLatestRelease(); assert.equal(h.personalBuild, true); assert.equal(h.latestAssets.fs.name, 'littlefs.bin.gz');
    await h.applyReleaseAsset('firmware'); assert.equal(requests.length, 0); assert.match(h.uploadMessage, /personal firmware/);
  });
  await test('compares date versions numerically', async () => {
    const { handler: h } = harness();
    for (const current of ['v2026.11.11', 'v2026.11.11-4-gabc-dev', 'v2026.12.1', 'v2027.1.1']) assert.equal(h.isSameOrNewer(current, 'v2026.11.11'), true);
    for (const current of ['v2026.9.30', 'v2026.11.9', 'unknown', '']) assert.equal(h.isSameOrNewer(current, 'v2026.11.11'), false);
    assert.equal(h.isSameOrNewer('v2026.11.11', 'v2026.11.11.1'), false);
    assert.equal(h.isSameOrNewer('v2026.11.11.1', 'v2026.11.11'), true);
    assert.equal(h.isSameOrNewer('v2026.11.11.1-3-gabc', 'v2026.11.11.1'), true);
  });
  await test('rejects incomplete and oversized downloads', async () => {
    const { handler: h, requests } = harness(); const download = h.downloadReleaseAsset({ size: 5, browser_download_url: '/asset' });
    requests[0].download(200, new Blob(['abc'])); await assert.rejects(download, /Incomplete/); assert.equal(h.downloading, false);
    const oversized = h.downloadReleaseAsset({ size: 0, browser_download_url: '/asset' });
    requests[1].download(200, new Blob([new Uint8Array(4 * 1024 * 1024 + 1)])); await assert.rejects(oversized, /large|Incomplete/);
  });
  await test('blocks manual upload during a release download', async () => {
    const { handler: h, requests } = harness(); h.downloading = true;
    assert.equal(await h.uploadBlob(file, '/api/v1/ota/fw'), false); assert.equal(requests.length, 0);
  });
  await test('does not start upload after a release download is cancelled', async () => {
    const { handler: h, requests } = harness(); h.latestAssets.firmware = { name: 'firmware.bin', size: file.size, browser_download_url: '/asset' };
    const apply = h.applyReleaseAsset('firmware'); assert.equal(requests.length, 1);
    requests[0].download(200, file); await h.cancelUpload(); await tick();
    // If a bug starts a second request, stop it so the test can finish.
    if (requests[1]) requests[1].onerror(); await apply; assert.equal(requests.length, 1);
  });
  await test('waits through the previous boot and temporary network loss', async () => {
    const { handler: h, state } = harness(); let polls = 0;
    state.api = async () => { ++polls; if (polls === 1) throw new Error('offline'); return reply({ boot_id: polls === 2 ? 'old' : 'new' }); };
    const health = await h.waitForRestart('old'); assert.equal(health.boot_id, 'new'); assert.equal(polls, 3);
  });
  console.log(`PASS OTA web transaction suite (${cases} cases)`);
})().catch(error => { console.error(error); process.exitCode = 1; });
