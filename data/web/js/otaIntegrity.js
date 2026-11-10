// SPDX-License-Identifier: GPL-3.0-or-later
// No secure-context API is needed: this also runs on the device's HTTP setup AP.
globalThis.SmallTvOta = (() => {
  const shifts = [7,12,17,22,5,9,14,20,4,11,16,23,6,10,15,21];
  const constants = Array.from({ length: 64 }, (_, i) => Math.floor(Math.abs(Math.sin(i + 1)) * 0x100000000) | 0);
  const crcTable = [0,0x04c11db7,0x09823b6e,0x0d4326d9,0x130476dc,0x17c56b6b,0x1a864db2,0x1e475005,
    0x2608edb8,0x22c9f00f,0x2f8ad6d6,0x2b4bcb61,0x350c9b64,0x31cd86d3,0x3c8ea00a,0x384fbdbd];
  const rotate = (value, bits) => (value << bits) | (value >>> (32 - bits));
  function md5(bytes) {
    const padded = new Uint8Array(Math.ceil((bytes.length + 9) / 64) * 64);
    padded.set(bytes); padded[bytes.length] = 128;
    const view = new DataView(padded.buffer);
    view.setUint32(padded.length - 8, (bytes.length * 8) >>> 0, true);
    view.setUint32(padded.length - 4, Math.floor(bytes.length / 0x20000000), true);
    let h0 = 0x67452301, h1 = 0xefcdab89 | 0, h2 = 0x98badcfe | 0, h3 = 0x10325476;
    for (let offset = 0; offset < padded.length; offset += 64) {
      let a = h0, b = h1, c = h2, d = h3;
      for (let i = 0; i < 64; ++i) {
        let f, g;
        if (i < 16) { f = (b & c) | (~b & d); g = i; }
        else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) % 16; }
        else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) % 16; }
        else { f = c ^ (b | ~d); g = (7 * i) % 16; }
        const next = (b + rotate((a + f + constants[i] + view.getInt32(offset + g * 4, true)) | 0,
          shifts[Math.floor(i / 16) * 4 + i % 4])) | 0;
        a = d; d = c; c = b; b = next;
      }
      h0 = (h0 + a) | 0; h1 = (h1 + b) | 0; h2 = (h2 + c) | 0; h3 = (h3 + d) | 0;
    }
    return [h0,h1,h2,h3].map(word => [0,8,16,24].map(bit => ((word >>> bit) & 255).toString(16).padStart(2, '0')).join('')).join('');
  }
  function crc8266(bytes) {
    let crc = 0xffffffff;
    for (let offset = 0; offset < bytes.length; ++offset) {
      const value = offset >= 4112 && offset < 4120 ? 0 : bytes[offset];
      crc = (crc << 4) ^ crcTable[(crc >>> 28) ^ (value >>> 4)];
      crc = (crc << 4) ^ crcTable[(crc >>> 28) ^ (value & 15)];
    }
    return crc >>> 0;
  }
  function firmwareValid(bytes) {
    if (bytes.length < 4128 || bytes[0] !== 0xe9 || bytes[4096] !== 0xe9) return false;
    const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    return view.getUint32(4112, true) === bytes.length && view.getUint32(4116, true) === crc8266(bytes);
  }
  function filesystemValid(bytes, size, blockSize) {
    if (bytes.length !== size || bytes.length < 32 || String.fromCharCode(...bytes.subarray(8, 16)) !== 'littlefs') return false;
    const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    const block = view.getUint32(24, true), count = view.getUint32(28, true);
    return (view.getUint32(20, true) >>> 16) === 2 && block >= 4096 &&
      (!blockSize || block === blockSize) && block * count === size;
  }
  async function readLimited(stream, maxBytes) {
    const reader = stream.getReader();
    const chunks = []; let length = 0;
    try {
      while (true) {
        const part = await reader.read();
        if (part.done) break;
        length += part.value.length;
        if (length > maxBytes) throw new Error('Expanded image exceeds this device filesystem size');
        chunks.push(part.value);
      }
    } catch (error) { await reader.cancel().catch(() => {}); throw error; }
    finally { reader.releaseLock(); }
    const bytes = new Uint8Array(length); let offset = 0;
    for (const chunk of chunks) { bytes.set(chunk, offset); offset += chunk.length; }
    return bytes;
  }
  async function prepare(file, kind, capabilities) {
    const fsSize = capabilities.filesystemBytes;
    const capacity = capabilities.capacityBytes;
    if (!Number.isSafeInteger(capacity) || capacity < 4096 || !file || !file.size) throw new Error('Invalid file or device capacity');
    if (file.size > Math.max(fsSize || 0, capacity)) throw new Error('File is too large for this device');
    let payload = new Uint8Array(await file.arrayBuffer());
    let name = file.name;
    if (kind === 'firmware') {
      if (/bridge/i.test(name)) throw new Error('Bridge firmware is only for migration from stock firmware');
      if (!firmwareValid(payload)) throw new Error('Firmware is incomplete, damaged or not an Arduino ESP8266 image');
      if (capabilities.requiredImageMarker) {
        const marker = capabilities.requiredImageMarker;
        let found = false;
        for (let i = 0; i + marker.length <= payload.length && !found; ++i) {
          found = true;
          for (let j = 0; j < marker.length; ++j) if (payload[i+j] !== marker.charCodeAt(j)) { found = false; break; }
        }
        if (!found) throw new Error('Choose your personal firmware.bin to keep fixed Wi-Fi');
      }
    } else if (kind === 'fs') {
      if (!capabilities.atomicFilesystem || !Number.isSafeInteger(fsSize) || fsSize <= 0)
        throw new Error('Install the current firmware before updating LittleFS');
      if (payload[0] === 0x1f && payload[1] === 0x8b) {
        if (typeof DecompressionStream === 'undefined') throw new Error('This browser needs gzip decompression support');
        const expanded = await readLimited(new Blob([payload]).stream().pipeThrough(new DecompressionStream('gzip')), fsSize);
        if (!filesystemValid(expanded, fsSize, capabilities.filesystemBlockBytes)) throw new Error('Not a matching LittleFS image');
      } else {
        if (!filesystemValid(payload, fsSize, capabilities.filesystemBlockBytes)) throw new Error('Not a matching LittleFS image');
        if (typeof CompressionStream === 'undefined') throw new Error('Choose littlefs.bin.gz or use a browser with gzip support');
        payload = await readLimited(new Blob([payload]).stream().pipeThrough(new CompressionStream('gzip')), capacity - 1);
        name += '.gz';
      }
    } else throw new Error('Unknown update type');
    if (payload.length >= capacity) throw new Error('Not enough staging space; existing firmware and files were kept');
    return { file: new File([payload], name, { type: 'application/octet-stream' }), size: payload.length, md5: md5(payload) };
  }
  return { md5, crc8266, firmwareValid, filesystemValid, prepare };
})();
