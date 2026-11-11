const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');

const brightness = { brightness: 60, night_enabled: true, night_brightness: 20, night_start_hour: 22, night_end_hour: 7 };
const reply = (body, ok = true) => ({ ok, json: async () => body });
const flush = () => new Promise(setImmediate);

(async () => {
  const calls = [], pending = [], errors = [];
  let fetch = (url, options) => new Promise((resolve, reject) => pending.push({ url, options, resolve, reject }));
  const context = vm.createContext({ console: { error: e => errors.push(e) },
    apiFetch: (url, options) => { calls.push({ url, options }); return fetch(url, options); } });
  vm.runInContext(fs.readFileSync('data/web/js/rotationHandler.js', 'utf8'), context);
  const handler = vm.runInContext('rotationHandler()', context);
  const init = handler.init();
  handler.init(); // Alpine automatic init plus x-init must issue only two reads.
  assert.equal(calls.length, 2);
  assert.equal(handler.loading, true);
  assert.equal(await handler.saveBrightness(), false);
  assert.equal(await handler.saveRotation(), false);
  pending.find(r => r.url.endsWith('/rotation')).resolve(reply({ rotation: 3 }));
  await flush();
  assert.equal(handler.rotation, 3);
  assert.equal(handler.rotationReady, true);
  assert.equal(handler.loading, true); // Fast rotation cannot unlock slow brightness.
  assert.equal(handler.brightnessReady, false);
  pending.find(r => r.url.endsWith('/brightness')).resolve(reply(brightness));
  await init;
  assert.equal(handler.loading, false);
  assert.equal(handler.brightnessReady, true);
  assert.equal(handler.nightStartHour, 22);
  assert.equal(handler.nightEndHour, 7);

  fetch = async () => reply({ status: 'error' }, false);
  assert.equal(await handler.fetchBrightness(), false);
  const readCount = calls.length;
  assert.equal(await handler.saveBrightness(), false);
  assert.equal(calls.length, readCount); // Never POST fallback defaults after a failed read.
  assert.equal(handler.brightness, 60);
  assert.match(handler.brightnessStatus, /Failed to load/);
  assert.equal(handler.loading, false);

  fetch = async () => reply({ ...brightness, night_start_hour: 0, night_end_hour: 23 });
  assert.equal(await handler.fetchBrightness(), true);
  assert.equal(handler.nightStartHour, 0);
  assert.equal(handler.nightEndHour, 23);
  for (const invalid of [{ ...brightness, brightness: 0 }, { ...brightness, night_start_hour: 24 },
                          { brightness: 60 }, { ...brightness, night_enabled: 'false' }]) {
    fetch = async () => reply(invalid);
    assert.equal(await handler.fetchBrightness(), false);
    assert.equal(handler.brightnessReady, false);
  }
  fetch = async () => reply(brightness);
  await handler.fetchBrightness();
  handler.brightness = 55;
  handler.nightStartHour = 21;
  handler.nightEndHour = 6;
  let sent;
  fetch = async (url, options) => {
    sent = JSON.parse(options.body);
    return reply({ status: 'ok', ...sent });
  };
  assert.equal(await handler.saveBrightness(), true);
  assert.deepEqual(sent, { ...brightness, brightness: 55, night_start_hour: 21, night_end_hour: 6 });
  assert.match(handler.brightnessStatus, /updated/);
  fetch = async () => reply({ status: 'ok', ...brightness }, false);
  assert.equal(await handler.saveBrightness(), false);
  assert.match(handler.brightnessStatus, /Failed to save/); // HTTP error cannot look saved.

  fetch = () => new Promise(resolve => pending.push({ resolve }));
  const save = handler.saveBrightness();
  const count = calls.length;
  assert.equal(await handler.saveRotation(), false);
  assert.equal(calls.length, count);
  pending.at(-1).resolve(reply({ status: 'ok', ...brightness }));
  assert.equal(await save, true);
  assert.equal(handler.pendingRequests, 0);
  assert.equal(handler.loading, false);
  assert.ok(errors.length > 0);
  console.log('PASS display concurrent reads/load failures/save gates/schedule fields/HTTP errors');
})().catch(error => { console.error(error); process.exitCode = 1; });
