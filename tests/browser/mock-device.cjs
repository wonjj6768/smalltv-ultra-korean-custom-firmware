// Local UI test device. No hardware operations are performed.
const http = require('node:http');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const crypto = require('node:crypto');
const zlib = require('node:zlib');
const root = path.resolve(__dirname, '../..');
const work = path.join(root, '.work/browser'); fs.mkdirSync(work, { recursive: true });
const context = vm.createContext({ Uint8Array, DataView, File, Blob, ArrayBuffer, CompressionStream, DecompressionStream });
vm.runInContext(fs.readFileSync(path.join(root, 'data/web/js/otaIntegrity.js'), 'utf8'), context);
const ota = context.SmallTvOta;
const firmware = Buffer.alloc(6208, 0x37);
firmware[0] = firmware[4096] = 0xe9; firmware[1] = firmware[4097] = 2; firmware[2] = 2;
firmware.write('SMALLTV_PERSONAL_WIFI_V1', 5000); firmware.writeUInt32LE(firmware.length, 4112);
firmware.writeUInt32LE(ota.crc8266(firmware), 4116);
fs.writeFileSync(path.join(work, 'firmware.bin'), firmware);
const damaged = Buffer.from(firmware); damaged[5000] ^= 1; fs.writeFileSync(path.join(work, 'damaged.bin'), damaged);
const littlefs = Buffer.alloc(8192, 255); littlefs.write('littlefs', 8);
littlefs.writeUInt32LE(0x20000, 20); littlefs.writeUInt32LE(4096, 24); littlefs.writeUInt32LE(2, 28);
fs.writeFileSync(path.join(work, 'littlefs.bin'), littlefs); fs.writeFileSync(path.join(work, 'littlefs.bin.gz'), zlib.gzipSync(littlefs));
const displayState = () => ({ rotation: 0, rotationReads: 0, brightnessReads: 0, brightnessWrites: [],
  brightness: { brightness: 60, night_enabled: true, night_brightness: 20, night_start_hour: 22, night_end_hour: 7 } });
let state = { mode: 'success', boot: 1, pending: false, uploads: 0, cancels: 0, filesystemReady: true, personal: true, ...displayState() };
let commitTimer = null, rebootTimer = null;
const json = (res, value, code = 200) => { res.writeHead(code, { 'Content-Type': 'application/json', 'Cache-Control': 'no-store' }); res.end(JSON.stringify(value)); };
const read = async req => { const parts = []; let length = 0; for await (const part of req) { length += part.length; if (length > 4 * 1024 * 1024) throw new Error('Too large'); parts.push(part); } return Buffer.concat(parts); };
function queueReboot() {
  state.pending = true;
  rebootTimer = setTimeout(() => { ++state.boot; state.pending = false; state.filesystemReady = state.mode !== 'filesystem-failed'; }, 1500);
}
const server = http.createServer(async (req, res) => {
  try {
    const url = new URL(req.url, 'http://127.0.0.1'); const route = url.pathname;
    if (route === '/__test/state') {
      if (req.method === 'POST') {
        const update = JSON.parse(await read(req)); clearTimeout(commitTimer); clearTimeout(rebootTimer);
        state = { mode: 'success', boot: state.boot + 1, pending: false, uploads: 0, cancels: 0, filesystemReady: true, personal: true, ...displayState(), ...update };
      }
      json(res, state); return;
    }
    if (route === '/api/v1/ota/capabilities') {
      json(res, { protocol: 2, capacityBytes: 65536, filesystemBytes: 8192, filesystemBlockBytes: 4096, atomicFilesystem: true,
        bootId: state.boot, rebootPending: state.pending, personalWifi: state.personal,
        requiredImageMarker: state.personal ? 'SMALLTV_PERSONAL_WIFI_V1' : undefined }); return;
    }
    if (route === '/api/v1/system/health') { json(res, { boot_id: state.boot, filesystem_ready: state.filesystemReady }); return; }
    if (route === '/api/v1/system/version') { json(res, { version: 'v2026.11.11-dev', profile: state.personal ? 'personal-wifi' : 'standard' }); return; }
    if (route === '/api/v1/system/update-available') { json(res, { status: 'ok' }); return; }
    if (route === '/api/v1/display/rotation') {
      if (req.method === 'POST') state.rotation = JSON.parse(await read(req)).rotation;
      else ++state.rotationReads;
      json(res, { status: 'ok', rotation: state.rotation }); return;
    }
    if (route === '/api/v1/display/brightness') {
      if (req.method === 'POST') {
        const update = JSON.parse(await read(req));
        state.brightnessWrites.push(update);
        if (state.mode === 'brightness-save-error') { json(res, { status: 'error' }, 500); return; }
        state.brightness = { ...state.brightness, ...update };
        json(res, { status: 'ok', ...state.brightness }); return;
      }
      ++state.brightnessReads;
      if (state.mode === 'brightness-load-error') { json(res, { status: 'error' }, 503); return; }
      const value = { ...state.brightness };
      if (state.mode === 'brightness-slow') setTimeout(() => json(res, value), 1500);
      else json(res, value);
      return;
    }
    if (route === '/api/v1/ota/cancel') {
      ++state.cancels; clearTimeout(commitTimer);
      json(res, { status: state.pending ? 'error' : 'ok', rebootPending: state.pending, message: state.pending ? 'Reboot pending' : 'No update is queued' }, state.pending ? 409 : 200); return;
    }
    if (route === '/api/v1/ota/fw' || route === '/api/v1/ota/fs') {
      ++state.uploads; const body = await read(req);
      const boundary = /boundary=([^;]+)/i.exec(req.headers['content-type'] || '')?.[1];
      if (!boundary) throw new Error('No multipart boundary');
      const start = body.indexOf('\r\n\r\n') + 4, end = body.lastIndexOf('\r\n--' + boundary);
      const bytes = body.subarray(start, end);
      if (bytes.length !== Number(req.headers['x-update-size']) || crypto.createHash('md5').update(bytes).digest('hex') !== req.headers['x-update-md5']) throw new Error('Transfer integrity failed');
      if (route.endsWith('/fw') && !ota.firmwareValid(bytes)) throw new Error('Firmware CRC failed');
      if (route.endsWith('/fs') && !ota.filesystemValid(zlib.gunzipSync(bytes), 8192, 4096)) throw new Error('LittleFS failed');
      if (state.mode === 'bad-json') { res.writeHead(200); res.end('not JSON'); return; }
      if (state.mode === 'http-error') { json(res, { status: 'error', message: 'Flash write failed' }, 500); return; }
      if (state.mode === 'committed-cancel') { queueReboot(); commitTimer = setTimeout(() => json(res, { status: 'ok', rebootPending: true }), 5000); return; }
      const accept = () => { queueReboot(); json(res, { status: 'ok', rebootPending: true }); };
      if (state.mode === 'slow') commitTimer = setTimeout(accept, 8000); else accept();
      return;
    }
    const mapping = { '/legacyupdate': 'recovery.html', '/recovery': 'recovery.html', '/ota-runtime.js': 'js/otaIntegrity.js', '/ota-upload.js': 'js/otaUploadHandler.js' };
    const relative = mapping[route] || (route === '/' ? 'index.html' : route.slice(1));
    const target = path.resolve(root, 'data/web', relative), base = path.join(root, 'data/web') + path.sep;
    if (!target.startsWith(base) || !fs.existsSync(target) || !fs.statSync(target).isFile()) { res.writeHead(404); res.end('Not found'); return; }
    res.writeHead(200, { 'Content-Type': target.endsWith('.js') ? 'application/javascript' : target.endsWith('.css') ? 'text/css' : 'text/html; charset=utf-8', 'Cache-Control': 'no-store' });
    fs.createReadStream(target).pipe(res);
  } catch (error) { if (!res.headersSent && !res.destroyed) json(res, { status: 'error', message: error.message }, 400); }
});
server.listen(8765, '127.0.0.1', () => console.log('Mock SmallTV UI: http://127.0.0.1:8765/legacyupdate; fixtures: .work/browser'));
