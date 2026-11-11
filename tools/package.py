#!/usr/bin/env python3
"""Collect the current build, symbols and matching checksums in outputs/."""
from pathlib import Path
import argparse
import gzip
import hashlib
import json
import re
import shutil
import subprocess
import sys
from verify_artifacts import checkout_version, verify, verify_firmware_version

ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / 'outputs'
FILES = {
    'firmware.bin': '.pio/build/esp12e/firmware.bin',
    'littlefs.bin': '.pio/build/esp12e/littlefs.bin',
    'bridge-firmware.bin': 'tools/bridge-firmware/.pio/build/esp12e-bridge/firmware.bin',
    'debug/firmware.elf': '.pio/build/esp12e/firmware.elf',
    'debug/bootloader.elf': '.pio/build/esp12e/bootloader/eboot.elf',
    'debug/bootloader-LICENSE.txt': '.pio/build/esp12e/bootloader/LICENSE',
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--personal', action='store_true')
    parser.add_argument('--output', type=Path, default=OUTPUT, help='Output directory inside the project')
    args = parser.parse_args()
    output = (ROOT / args.output).resolve()
    if output == ROOT or not output.is_relative_to(ROOT):
        raise SystemExit('The output directory must stay inside this project')
    files = dict(FILES)
    if args.personal:
        files['firmware.bin'] = '.pio/build/esp12e-personal/firmware.bin'
        files['debug/firmware.elf'] = '.pio/build/esp12e-personal/firmware.elf'
        files['debug/bootloader.elf'] = '.pio/build/esp12e-personal/bootloader/eboot.elf'
        files['debug/bootloader-LICENSE.txt'] = '.pio/build/esp12e-personal/bootloader/LICENSE'
    for source in files.values():
        if not (ROOT / source).is_file():
            raise SystemExit(f'Missing build output: {source}')
    version = checkout_version()
    header = (ROOT / 'include/project_version.h').read_text(encoding='utf-8')
    match = re.search(r'^#define PROJECT_VER "([^"]+)"', header, re.MULTILINE)
    if not match or match.group(1) != version:
        raise SystemExit('The firmware version differs from the checkout. Rebuild firmware before packaging.')
    image = (ROOT / files['firmware.bin']).read_bytes()
    verify_firmware_version(image, version)
    marker = b'SMALLTV_PERSONAL_WIFI_V1'
    if (marker in image) != args.personal:
        raise SystemExit('Selected firmware profile does not match the package profile.')
    # A failed/restarted package must not leave an older success report beside
    # newly copied images. Only publish readiness after all final-image checks.
    report = output / 'verification/artifact-integrity.json'
    report.unlink(missing_ok=True)
    checksums = []
    for name, source in files.items():
        target = output / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / source, target)
        if not name.startswith('debug/'):
            checksums.append(f'{hashlib.sha256(target.read_bytes()).hexdigest()}  {name}\n')
    filesystem = (output / 'littlefs.bin').read_bytes()
    compressed = gzip.compress(filesystem, compresslevel=9, mtime=0)
    (output / 'littlefs.bin.gz').write_bytes(compressed)
    checksums.append(f'{hashlib.sha256(compressed).hexdigest()}  littlefs.bin.gz\n')
    (output / 'SHA256SUMS.txt').write_text(''.join(checksums), encoding='ascii')
    debug_checksums = ''.join(f'{hashlib.sha256((output / name).read_bytes()).hexdigest()}  {Path(name).name}\n'
                              for name in files if name.startswith('debug/'))
    (output / 'debug/SHA256SUMS.txt').write_text(debug_checksums, encoding='ascii')
    verification = verify(output, args.personal, version)
    subprocess.run(['node', 'tests/built-images.test.cjs', str(output)], cwd=ROOT, check=True)
    subprocess.run([sys.executable, 'tools/test_bootloader.py', '--images', str(output)], cwd=ROOT, check=True)
    verification['bootloaderSimulation'] = 'passed'
    verification['version'] = version
    verification['sourceCommit'] = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()
    (output / 'verification').mkdir(exist_ok=True)
    temporary_report = report.with_suffix('.tmp')
    temporary_report.write_text(json.dumps(verification, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    temporary_report.replace(report)
    shutil.copyfile(ROOT / 'docs/stability-validation.md', output / 'validation.md')
    profile = json.loads((ROOT / '.private/wifi.json').read_text(encoding='utf-8-sig')) if args.personal else {}
    profile_note = f'개인용 고정 Wi-Fi 빌드 / SSID: {profile["ssid"]}\n' if args.personal else '일반 Wi-Fi 설정 빌드\n'
    (output / 'README-KO.txt').write_text(
        f'SmallTV-Ultra 안정성 개선 빌드: {version}\n{profile_note}\n'
        '이미 커스텀 펌웨어를 쓰는 기기: 웹 UI에서 firmware.bin을 업데이트합니다.\n'
        '재부팅을 확인한 뒤 littlefs.bin.gz를 업데이트합니다. 새 업데이터는 littlefs.bin도 자동 압축합니다.\n'
        '내장 업데이트/복구 주소: http://<기기-IP>/legacyupdate\n'
        '새 펌웨어는 개인 설정을 별도 저널에 보관해 LittleFS 교체 후 복원합니다.\n'
        '개인용 고정 Wi-Fi 기기에는 계속 개인용 firmware.bin을 사용하세요.\n'
        '순정 펌웨어에서 전환할 때만 bridge-firmware.bin을 먼저 사용합니다.\n'
        'debug/firmware.elf는 이 빌드의 예외 로그 분석용이며 기기에 업로드하지 않습니다.\n'
        '기존 밝기 설정은 유지됩니다. 발열을 줄이려면 주간 60%, 야간 20%를 권장합니다.\n'
        '자동 검증 로그: verification/ 및 validation.md\n'
        '실기기의 7일 이상 연속 운전과 표면 온도 측정은 별도로 필요합니다.\n', encoding='utf-8')
    print(f'Packaged {version}: {output}')


if __name__ == '__main__':
    main()
