const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');

(async () => {
  const timers = new Map();
  let timerId = 0;
  let reply = { status: 'queued', syncing: true, lastOk: false, lastSyncTime: 0, lastStatus: 'syncing' };
  const context = vm.createContext({
    console,
    setTimeout: (fn) => { timers.set(++timerId, fn); return timerId; },
    clearTimeout: (id) => timers.delete(id),
    apiFetch: async () => ({ json: async () => reply }),
  });
  vm.runInContext(fs.readFileSync(path.join(__dirname, '../data/web/js/ntpHandler.js'), 'utf8'), context);
  const handler = vm.runInContext('ntpHandler()', context);
  handler.syncNow();
  await new Promise(setImmediate);
  assert.equal(handler.lastOk, false);
  assert.equal(handler.loading, true);
  assert.equal(handler.syncing, true);
  assert.equal(timers.size, 1);
  reply = { syncing: false, lastOk: true, lastSyncTime: 1794351600, lastStatus: 'Synced' };
  await handler.fetchStatus();
  assert.equal(handler.loading, false);
  assert.equal(handler.lastOk, true);
  assert.equal(handler.lastSyncTime, 1794351600);
  handler.destroy();
  assert.equal(timers.size, 0);
  console.log('PASS NTP web UI queued/success status');
})().catch((error) => { console.error(error); process.exitCode = 1; });
