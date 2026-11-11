const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');

(async () => {
  let data = {
    status: 'ok', hasData: true, stale: false, currentTemperature: -2.1, currentHumidity: 55,
    forecast: [{ time: Date.UTC(2026, 10, 11, 15) / 1000, temperature: 3, humidity: 60 }],
  };
  let offline = false;
  const errors = [];
  const context = vm.createContext({ console: { ...console, error: (error) => errors.push(error) },
    apiFetch: async () => { if (offline) throw new Error('offline'); return { json: async () => data }; } });
  vm.runInContext(fs.readFileSync('data/web/js/clockHandler.js', 'utf8'), context);
  const handler = vm.runInContext('clockHandler()', context);
  assert.equal(await handler.fetchWeatherStatus(), true);
  assert.match(handler.currentSummary, /-2\.1℃/);
  assert.doesNotMatch(handler.currentSummary, /갱신 지연/);
  assert.match(handler.forecastSummary[0], /^15시/);
  const lastSummary = handler.currentSummary;
  offline = true;
  assert.equal(await handler.fetchWeatherStatus(), false);
  assert.equal(handler.weatherStatus, 'weather status unavailable');
  assert.equal(handler.currentSummary, lastSummary);
  assert.equal(errors.length, 1);
  offline = false;

  data.stale = true;
  await handler.fetchWeatherStatus();
  assert.match(handler.currentSummary, /날씨 갱신 지연/);
  assert.equal(handler.forecastSummary.length, 1);

  data.stale = false;
  await handler.fetchWeatherStatus();
  assert.doesNotMatch(handler.currentSummary, /갱신 지연/);
  delete data.stale; // The refreshed frontend remains compatible with older firmware.
  await handler.fetchWeatherStatus();
  assert.doesNotMatch(handler.currentSummary, /갱신 지연/);

  data.hasData = false;
  data.stale = true;
  await handler.fetchWeatherStatus();
  assert.equal(handler.currentSummary, '');
  assert.equal(handler.forecastSummary.length, 0);
  console.log('PASS dashboard fresh/stale/offline/recovered/legacy weather status');
})().catch((error) => { console.error(error); process.exitCode = 1; });
