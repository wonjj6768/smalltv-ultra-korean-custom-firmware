const assert = require('node:assert/strict');
const crypto = require('node:crypto');
const fs = require('node:fs');
const vm = require('node:vm');
const zlib = require('node:zlib');
const context = vm.createContext({ Uint8Array, DataView, ArrayBuffer, File, Blob, CompressionStream, DecompressionStream });
vm.runInContext(fs.readFileSync('data/web/js/otaIntegrity.js', 'utf8'), context);
const ota = context.SmallTvOta;
function crcReference(bytes) {
  let crc = 0xffffffff;
  for (let i=0;i<bytes.length;++i) {
    const value = i>=4112 && i<4120 ? 0 : bytes[i];
    for (let bit=7;bit>=0;--bit) {
      const high = (crc >>> 31) !== ((value >>> bit) & 1);
      crc <<= 1; if (high) crc ^= 0x04c11db7;
    }
  }
  return crc >>> 0;
}
(async () => {
  for (const length of [...Array(260).keys(), 511,512,513,1024,4096,65536]) {
    const bytes = crypto.randomBytes(length);
    assert.equal(ota.md5(bytes), crypto.createHash('md5').update(bytes).digest('hex'));
  }
  const firmware = crypto.randomBytes(6208);
  firmware[0] = firmware[4096] = 0xe9;
  firmware.writeUInt32LE(firmware.length, 4112);
  firmware.writeUInt32LE(crcReference(firmware), 4116);
  assert.equal(ota.firmwareValid(firmware), true);
  const caps = { capacityBytes: 16384, filesystemBytes: 8192, atomicFilesystem: true };
  const prepared = await ota.prepare(new File([firmware], 'firmware.bin'), 'firmware', caps);
  assert.equal(prepared.size, firmware.length);
  assert.equal(prepared.md5, crypto.createHash('md5').update(firmware).digest('hex'));
  const personalCaps = { ...caps, requiredImageMarker: 'SMALLTV_PERSONAL_WIFI_V1' };
  await assert.rejects(ota.prepare(new File([firmware], 'firmware.bin'), 'firmware', personalCaps), /personal firmware/);
  for (const position of [4200, firmware.length - personalCaps.requiredImageMarker.length]) {
    const personal = Buffer.from(firmware); personal.write(personalCaps.requiredImageMarker, position);
    personal.writeUInt32LE(crcReference(personal), 4116);
    assert.equal((await ota.prepare(new File([personal], 'firmware.bin'), 'firmware', personalCaps)).size, firmware.length);
  }
  for (const offset of [0,4096,4112,4116,5000,6207]) {
    const damaged = Buffer.from(firmware); damaged[offset] ^= 1;
    await assert.rejects(ota.prepare(new File([damaged], 'firmware.bin'), 'firmware', caps));
  }
  await assert.rejects(ota.prepare(new File([firmware.subarray(0,-1)], 'firmware.bin'), 'firmware', caps));
  const raw = Buffer.alloc(8192, 255); raw.write('littlefs', 8);
  raw.writeUInt32LE(0x00020000, 20); raw.writeUInt32LE(4096, 24); raw.writeUInt32LE(2, 28);
  const compressed = await ota.prepare(new File([raw], 'littlefs.bin'), 'fs', caps);
  const gzip = Buffer.from(await compressed.file.arrayBuffer());
  assert.deepEqual(zlib.gunzipSync(gzip), raw);
  assert.equal(compressed.md5, crypto.createHash('md5').update(gzip).digest('hex'));
  const acceptedGzip = await ota.prepare(new File([gzip], 'littlefs.bin.gz'), 'fs', caps);
  assert.equal(acceptedGzip.size, gzip.length);
  const corruptGzip = Buffer.from(gzip); corruptGzip[corruptGzip.length-8] ^= 1;
  await assert.rejects(ota.prepare(new File([corruptGzip], 'littlefs.bin.gz'), 'fs', caps));
  await assert.rejects(ota.prepare(new File([gzip.subarray(0,-1)], 'littlefs.bin.gz'), 'fs', caps));
  await assert.rejects(ota.prepare(new File([zlib.gzipSync(Buffer.alloc(9000))], 'littlefs.bin.gz'), 'fs', caps));
  await assert.rejects(ota.prepare(new File([raw.subarray(0,4096)], 'littlefs.bin'), 'fs', caps));
  await assert.rejects(ota.prepare(new File([raw], 'littlefs.bin'), 'fs', {...caps, atomicFilesystem:false}));
  console.log('PASS OTA browser MD5 oracle/firmware CRC/gzip corruption/size/type validation');
})().catch(error => { console.error(error); process.exitCode=1; });
