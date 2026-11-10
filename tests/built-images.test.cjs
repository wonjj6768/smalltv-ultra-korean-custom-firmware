const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const crypto = require('node:crypto');
const zlib = require('node:zlib');

(async () => {
  const root = path.resolve(__dirname, '..');
  const directory = path.resolve(process.argv[2] || path.join(root, 'outputs'));
  const context = vm.createContext({ Uint8Array, DataView, ArrayBuffer, File, Blob, CompressionStream, DecompressionStream });
  vm.runInContext(fs.readFileSync(path.join(root, 'data/web/js/otaIntegrity.js'), 'utf8'), context);
  const ota = context.SmallTvOta;
  const image = fs.readFileSync(path.join(directory, 'firmware.bin'));
  const raw = fs.readFileSync(path.join(directory, 'littlefs.bin'));
  const gzip = fs.readFileSync(path.join(directory, 'littlefs.bin.gz'));
  const bridge = fs.readFileSync(path.join(directory, 'bridge-firmware.bin'));
  const caps = { capacityBytes: 0x200000 - Math.ceil(image.length / 4096) * 4096 - 4096,
    filesystemBytes: 2072576, filesystemBlockBytes: 8192, atomicFilesystem: true };
  if (image.includes(Buffer.from('SMALLTV_PERSONAL_WIFI_V1'))) caps.requiredImageMarker = 'SMALLTV_PERSONAL_WIFI_V1';
  for (const [name, kind, bytes] of [['firmware.bin', 'firmware', image], ['littlefs.bin.gz', 'fs', gzip], ['littlefs.bin', 'fs', raw]]) {
    const prepared = await ota.prepare(new File([bytes], name), kind, caps);
    const transmitted = Buffer.from(await prepared.file.arrayBuffer());
    assert.equal(prepared.size, transmitted.length);
    assert.equal(prepared.md5, crypto.createHash('md5').update(transmitted).digest('hex'));
    if (kind === 'fs') assert.deepEqual(zlib.gunzipSync(transmitted), raw);
    else assert.deepEqual(transmitted, image);
    console.log(`PASS production browser accepts built ${name} (${prepared.size} transfer bytes)`);
  }
  await assert.rejects(ota.prepare(new File([bridge], 'bridge-firmware.bin'), 'firmware', caps), /migration/);
  console.log('PASS production browser rejects bridge image on the main updater');
})().catch(error => { console.error(error); process.exitCode = 1; });
