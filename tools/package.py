#!/usr/bin/env python3
"""Collect the current build, symbols and matching checksums in outputs/."""
from pathlib import Path
import hashlib
import re
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / 'outputs'
FILES = {
    'firmware.bin': '.pio/build/esp12e/firmware.bin',
    'littlefs.bin': '.pio/build/esp12e/littlefs.bin',
    'bridge-firmware.bin': 'tools/bridge-firmware/.pio/build/esp12e-bridge/firmware.bin',
    'debug/firmware.elf': '.pio/build/esp12e/firmware.elf',
}


def main():
    for source in FILES.values():
        if not (ROOT / source).is_file():
            raise SystemExit(f'Missing build output: {source}')
    version = subprocess.check_output(
        ['git', 'describe', '--tags', '--always', '--dirty=-dev', '--broken=-dev', '--abbrev=8'],
        cwd=ROOT, text=True).strip()
    header = (ROOT / 'include/project_version.h').read_text(encoding='utf-8')
    match = re.search(r'^#define PROJECT_VER "([^"]+)"', header, re.MULTILINE)
    if not match or match.group(1) != version:
        raise SystemExit('The firmware version differs from the checkout. Rebuild firmware before packaging.')
    checksums = []
    for name, source in FILES.items():
        target = OUTPUT / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / source, target)
        checksums.append(f'{hashlib.sha256(target.read_bytes()).hexdigest()}  {name}\n')
    (OUTPUT / 'SHA256SUMS.txt').write_text(''.join(checksums), encoding='ascii')
    shutil.copyfile(ROOT / 'docs/stability-validation.md', OUTPUT / 'validation.md')
    (OUTPUT / 'README-KO.txt').write_text(
        f'SmallTV-Ultra 장기 운전 개선 빌드: {version}\n\n'
        '이미 커스텀 펌웨어를 쓰는 기기: 웹 UI에서 firmware.bin을 업데이트합니다.\n'
        'NTP 상태 화면도 갱신하려면 littlefs.bin을 업데이트합니다.\n'
        'LittleFS 업데이트 전 Dashboard의 기상청 키와 지역 설정을 기록하세요. '
        '파일시스템 이미지에는 개인 설정이 없으므로 업데이트 후 다시 입력해야 합니다.\n'
        '순정 펌웨어에서 전환할 때만 bridge-firmware.bin을 먼저 사용합니다.\n'
        'debug/firmware.elf는 이 빌드의 예외 로그 분석용이며 기기에 업로드하지 않습니다.\n'
        '기존 밝기 설정은 유지됩니다. 발열을 줄이려면 주간 60%, 야간 20%를 권장합니다.\n'
        '자동 검증 로그: verification/ 및 validation.md\n'
        '실기기의 7일 이상 연속 운전과 표면 온도 측정은 별도로 필요합니다.\n', encoding='utf-8')
    print(f'Packaged {version}: {OUTPUT}')


if __name__ == '__main__':
    main()
