#!/usr/bin/env python3
"""Verify installable images, staging space, checksums and the chosen Wi-Fi profile."""
from pathlib import Path
import argparse
import gzip
import hashlib
import json
import struct
import subprocess
from bootloader import MARKER as BOOTLOADER_MARKER
from verify_web_filesystem import verify_web_filesystem

ROOT = Path(__file__).resolve().parents[1]
MARKER = b'SMALLTV_PERSONAL_WIFI_V1'


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def checkout_version():
    return subprocess.check_output(
        ['git', 'describe', '--tags', '--always', '--dirty=-dev', '--broken=-dev', '--abbrev=8'],
        cwd=ROOT, text=True).strip()


def verify_firmware_version(data, expected):
    # buildfs also regenerates project_version.h. Checking that header alone
    # can therefore pair an old firmware binary with a new checkout/version.
    require(bool(expected) and expected.encode('utf-8') + b'\0' in data,
            'The firmware image version differs from the checkout. Rebuild firmware before packaging.')
    return expected


def firmware(path):
    data = path.read_bytes()
    require(4128 <= len(data) <= 1044464, f'Invalid firmware length: {path.name}')
    require(data[0] == data[4096] == 0xe9 and 0 < data[1] <= 16 and 0 < data[4097] <= 16,
            f'Invalid firmware headers: {path.name}')
    length, expected = struct.unpack_from('<II', data, 4112)
    require(length == len(data), f'Truncated firmware: {path.name}')
    table = []
    for byte in range(256):
        value = byte << 24
        for _ in range(8):
            value = ((value << 1) ^ (0x04c11db7 if value & 0x80000000 else 0)) & 0xffffffff
        table.append(value)
    crc = 0xffffffff
    for offset, byte in enumerate(data):
        if 4112 <= offset < 4120:
            byte = 0
        crc = ((crc << 8) & 0xffffffff) ^ table[(crc >> 24) ^ byte]
    require(crc == expected, f'Firmware CRC mismatch: {path.name}')
    return data


def verify(directory, personal=False, expected_version=None):
    directory = directory.resolve()
    require(directory.is_relative_to(ROOT), 'Artifacts must stay inside this project')
    names = {'firmware.bin', 'littlefs.bin', 'littlefs.bin.gz', 'bridge-firmware.bin'}
    seen = set()
    for line in (directory / 'SHA256SUMS.txt').read_text(encoding='ascii').splitlines():
        checksum, name = line.split('  ', 1)
        require(name in names and name not in seen, 'Unexpected checksum entry')
        require(hashlib.sha256((directory / name).read_bytes()).hexdigest() == checksum, f'SHA-256 mismatch: {name}')
        seen.add(name)
    require(seen == names, 'Incomplete artifact checksum list')
    main = firmware(directory / 'firmware.bin')
    expected_version = checkout_version() if expected_version is None else expected_version
    verify_firmware_version(main, expected_version)
    bridge = firmware(directory / 'bridge-firmware.bin')
    require(BOOTLOADER_MARKER in main[:4096] and BOOTLOADER_MARKER in bridge[:4096],
            'The fixed SmallTV bootloader is missing. Rebuild main and bridge firmware.')
    require((MARKER in main) == personal and MARKER not in bridge, 'Incorrect firmware profile')
    raw = (directory / 'littlefs.bin').read_bytes()
    compressed = (directory / 'littlefs.bin.gz').read_bytes()
    require(gzip.decompress(compressed) == raw, 'Compressed filesystem differs from raw filesystem')
    require(len(raw) == 2072576 and raw[8:16] == b'littlefs', 'Invalid LittleFS image')
    version, block, count = struct.unpack_from('<III', raw, 20)
    require(version >> 16 == 2 and block == 8192 and block * count == len(raw), 'Incorrect LittleFS geometry')
    web_versions = verify_web_filesystem(directory / 'littlefs.bin')
    capacity = 0x200000 - ((len(main) + 4095) & ~4095) - 4096
    require(max(len(main), len(compressed)) < capacity, 'Images do not fit the new firmware staging area')
    for relative in ('recovery.html', 'js/otaIntegrity.js', 'js/otaUploadHandler.js'):
        content = (ROOT / 'data/web' / relative).read_text(encoding='utf-8').encode('utf-8')
        require(content in main, f'Embedded recovery asset is stale: {relative}. Rebuild the firmware.')
    if personal:
        profile = json.loads((ROOT / '.private/wifi.json').read_text(encoding='utf-8-sig'))
        for key in ('ssid', 'password'):
            require(profile[key].encode() + b'\0' in main, f'Personal {key} is missing from the selected image')
        generic_path = ROOT / '.pio/build/esp12e/firmware.bin'
        require(generic_path.is_file(), 'Build standard firmware to verify profile separation')
        generic = firmware(generic_path)
        verify_firmware_version(generic, expected_version)
        require(MARKER not in generic, 'Standard firmware contains a personal profile marker')
        password = profile['password'].encode()
        if password:
            require(password not in generic and password not in bridge and password not in raw,
                    'Personal credentials were found in a shared image')
    result = {'profile': 'personal-wifi' if personal else 'standard', 'firmwareVersion': expected_version,
              'firmwareBytes': len(main),
              'bridgeBytes': len(bridge), 'filesystemBytes': len(raw), 'compressedFilesystemBytes': len(compressed),
              'stagingBytes': capacity, 'checksums': 'passed', 'firmwareCrc': 'passed', 'fixedBootloader': 'present',
              'embeddedRecovery': 'passed', 'webAssetVersions': web_versions,
              'profileSeparation': 'passed' if personal else 'standard'}
    print(json.dumps(result, ensure_ascii=False))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--directory', type=Path, default=ROOT / 'outputs')
    parser.add_argument('--personal', action='store_true')
    args = parser.parse_args()
    verify(args.directory, args.personal)


if __name__ == '__main__':
    main()
