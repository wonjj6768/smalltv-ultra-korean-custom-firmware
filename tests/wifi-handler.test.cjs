const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');

(async () => {
  let response, failure = false, ok = true; const calls = [];
  const context = vm.createContext({
    setTimeout: fn => fn(), document: { getElementById: () => null },
    apiFetch: async (url, options) => {
      calls.push({ url, options }); if (failure) throw new Error('offline');
      return { ok, json: async () => response };
    },
  });
  vm.runInContext(fs.readFileSync(path.join(__dirname, '../data/web/js/wifiHandler.js'), 'utf8'), context);
  const h = vm.runInContext('wifiHandler()', context);
  response = [
    { ssid: 'mesh', rssi: -70, enc: 4 }, { ssid: 'mesh', rssi: '-40', enc: '4' },
    { ssid: 'open-sdk', rssi: -65, enc: 7 }, { ssid: 'open-legacy', rssi: -55, enc: 0 },
  ];
  await h.scan(); assert.equal(h.scanning, false); assert.equal(h.networks.length, 4);
  assert.equal(h.networks[0].rssi, -40); assert.equal(h.networks[0].secured, true);
  assert.equal(h.networks.find(n => n.ssid === 'open-sdk').secured, false);
  assert.equal(h.networks.find(n => n.ssid === 'open-legacy').secured, false);
  assert.equal(h.networks.filter(n => n.ssid === 'mesh').length, 2);
  h.password = 'previous'; h.selectNetwork(h.networks[0]); assert.equal(h.password, ''); assert.equal(h.ssid, 'mesh');
  response = { status: 'connected', ip: '192.0.2.50' };
  await h.quickConnect({ ssid: 'open-sdk', secured: false });
  const sent = JSON.parse(calls.at(-1).options.body);
  assert.equal(sent.ssid, 'open-sdk'); assert.equal(sent.password, ''); assert.equal(h.connecting, false);
  assert.match(h.statusMsg, /Connected/); assert.equal(h.password, '');
  response = { status: 'error', message: 'save failed' }; h.password = 'retry';
  await h.connect(); assert.match(h.statusMsg, /save failed/); assert.equal(h.password, 'retry');
  ok = false; response = { status: 'connected', message: 'save failed', settingsSaved: false };
  await h.connect(); assert.match(h.statusMsg, /save failed/); assert.equal(h.password, 'retry'); ok = true;
  failure = true; await h.connect(); assert.equal(h.connecting, false); assert.equal(h.statusMsg, 'Request failed');
  await h.scan(); assert.equal(h.scanning, false); assert.equal(h.networks.length, 0);
  failure = false; response = { fixed: true, fixedSsid: 'fixed-router', connected: false };
  await h.init(); assert.equal(h.fixed, true); assert.equal(h.ssid, 'fixed-router'); assert.match(h.statusMsg, /Fixed Wi-Fi/);
  const before = calls.length;
  h.selectNetwork({ ssid: 'other' }); await h.quickConnect({ ssid: 'other', secured: false }); await h.connect(); await h.forget();
  assert.equal(calls.length, before); assert.equal(h.ssid, 'fixed-router');
  response = { fixed: false, connected: true, ssid: 'saved', ip: '192.0.2.51' };
  await h.init(); assert.equal(h.fixed, false); assert.equal(h.ssid, 'saved'); assert.match(h.statusMsg, /192.0.2.51/);
  await h.forget(); assert.equal(h.ssid, ''); assert.equal(h.password, '');
  console.log('PASS Wi-Fi UI fixed profile/open network/mesh sorting/failure recovery');
})().catch(error => { console.error(error); process.exitCode = 1; });
