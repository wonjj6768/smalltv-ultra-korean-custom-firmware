// Real page + bundled Alpine in a local DOM implementation; no browser or device access.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { execFileSync } = require('node:child_process');
const root = path.resolve(__dirname, '../..');
const { JSDOM, VirtualConsole } = require(path.join(root, '.tools/web-ui-tests/node_modules/jsdom'));
const baselineRef = process.argv.find(value => value.startsWith('--baseline='))?.slice('--baseline='.length);
if (baselineRef && !/^[a-f0-9]{7,40}$/.test(baselineRef)) throw new Error('Pass a verified source commit to --baseline=');
const baseline = Boolean(baselineRef);
const source = file => baseline ? execFileSync('git', ['show', `${baselineRef}:${file}`], { cwd: root, encoding: 'utf8' })
  : fs.readFileSync(path.join(root, file), 'utf8');
const html = source('data/web/rotation.html');
const handler = source('data/web/js/rotationHandler.js');
const alpine = fs.readFileSync(path.join(root, 'data/web/js/alpinejs.min.js'), 'utf8');
const values = { brightness: 60, night_enabled: true, night_brightness: 20, night_start_hour: 22, night_end_hour: 7 };
const settle = async () => { for (let i = 0; i < 5; ++i) await new Promise(resolve => setTimeout(resolve, 0)); };
const reply = (data, ok = true) => ({ ok, json: async () => data });
const report = { baseline, baselineRef, engine: 'jsdom + bundled Alpine', cases: [] };

async function page() {
  const failures = [], requests = [];
  const console = new VirtualConsole();
  console.on('jsdomError', error => failures.push(error.message));
  const dom = new JSDOM(html, { url: 'http://device.test/rotation.html', runScripts: 'outside-only',
    pretendToBeVisual: true, virtualConsole: console });
  dom.window.apiFetch = (url, options = {}) => new Promise((resolve, reject) => requests.push({ url, options, resolve, reject }));
  dom.window.eval(handler);
  dom.window.eval(alpine);
  await settle();
  const document = dom.window.document;
  const select = name => Array.from(document.querySelectorAll('select')).find(el => el.getAttribute('x-model.number') === name);
  const button = text => Array.from(document.querySelectorAll('button')).find(el => el.textContent.trim() === text);
  const refreshBrightness = () => Array.from(document.querySelectorAll('button')).filter(el => el.textContent.trim() === 'Refresh')[1];
  return { dom, document, requests, failures, select, button, refreshBrightness };
}

async function load(p, brightness = values, rotation = 3) {
  for (const request of p.requests.filter(r => r.url.endsWith('/rotation'))) request.resolve(reply({ rotation }));
  await settle();
  if (!baseline) {
    assert.equal(p.button('Save Brightness').disabled, true);
    assert.equal(p.button('Save Rotation').disabled, true);
  }
  for (const request of p.requests.filter(r => r.url.endsWith('/brightness'))) request.resolve(reply(brightness));
  await settle();
}

(async () => {
  const p = await page();
  try {
    await load(p);
    const selected = { start: p.select('nightStartHour').value, end: p.select('nightEndHour').value };
    if (baseline) {
      assert.deepEqual(selected, { start: '0', end: '0' });
      assert.equal(p.requests.length, 4);
      report.cases.push({ name: 'reproduced stale schedule and duplicate initialization', selected, reads: p.requests.length });
    } else {
      assert.deepEqual(selected, { start: '22', end: '7' });
      assert.equal(p.requests.length, 2);
      assert.equal(p.document.getElementById('display-brightness').value, '60');
      assert.equal(p.button('Save Brightness').disabled, false);
      report.cases.push({ name: 'saved schedule loaded', selected, reads: p.requests.length });
      const change = (element, value) => { element.value = value; element.dispatchEvent(new p.dom.window.Event('change', { bubbles: true })); };
      change(p.select('nightStartHour'), '21');
      change(p.select('nightEndHour'), '6');
      p.button('Save Brightness').click();
      await settle();
      const post = p.requests.at(-1);
      assert.equal(post.options.method, 'POST');
      const sent = JSON.parse(post.options.body);
      assert.deepEqual(sent, { ...values, night_start_hour: 21, night_end_hour: 6 });
      post.resolve(reply({ status: 'ok', ...sent }));
      await settle();
      assert.equal(p.select('nightStartHour').value, '21');
      assert.equal(p.select('nightEndHour').value, '6');
      assert.match(p.document.body.textContent, /Brightness updated/);
      report.cases.push({ name: 'visible selected schedule submitted', sent });
    }
    assert.deepEqual(p.failures, []);
  } finally { p.dom.window.close(); }

  if (!baseline) {
    const failed = await page();
    try {
      failed.requests.find(r => r.url.endsWith('/rotation')).resolve(reply({ rotation: 0 }));
      failed.requests.find(r => r.url.endsWith('/brightness')).resolve(reply({ status: 'error' }, false));
      await settle();
      assert.equal(failed.button('Save Brightness').disabled, true);
      assert.equal(failed.refreshBrightness().disabled, false);
      failed.button('Save Brightness').click();
      assert.equal(failed.requests.length, 2);
      failed.refreshBrightness().click(); await settle();
      failed.requests.at(-1).resolve(reply({ ...values, night_start_hour: 0, night_end_hour: 23 }));
      await settle();
      assert.equal(failed.select('nightStartHour').value, '0');
      assert.equal(failed.select('nightEndHour').value, '23');
      assert.equal(failed.button('Save Brightness').disabled, false);
      failed.button('Save Brightness').click(); await settle();
      failed.requests.at(-1).resolve(reply({ status: 'error' }, false)); await settle();
      assert.match(failed.document.body.textContent, /Failed to save brightness/);
      assert.deepEqual(failed.failures, []);
      report.cases.push({ name: 'failed read blocked defaults; refresh recovered; HTTP save failure visible' });
    } finally { failed.dom.window.close(); }
  }
  fs.mkdirSync(path.join(root, 'outputs/verification'), { recursive: true });
  fs.writeFileSync(path.join(root, `outputs/verification/display-dom${baseline ? '-baseline' : ''}.json`), JSON.stringify(report, null, 2) + '\n');
  console.log(`${baseline ? 'REPRODUCED' : 'PASS'} actual display DOM/Alpine schedule, reads and save behavior`);
})().catch(error => { console.error(error); process.exitCode = 1; });
