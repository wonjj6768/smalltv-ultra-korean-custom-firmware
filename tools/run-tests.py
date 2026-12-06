#!/usr/bin/env python3
"""Compile production firmware services against a deterministic hardware adapter."""
from pathlib import Path
import argparse
import os
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / '.work' / 'tests'


def gfx_test(compiler):
    from gfx_flash_tables import generate
    gfx = ROOT / '.pio/libdeps/esp12e/GFX Library for Arduino/src'
    if not gfx.is_dir():
        raise SystemExit('Build firmware first to install GFX for the flash-table test.')
    header = generate(gfx, BUILD / 'gfx-flash')
    executable = BUILD / ('GfxTablesTests.exe' if os.name == 'nt' else 'GfxTablesTests')
    subprocess.run([compiler, '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-format',
                    '-D_CRT_SECURE_NO_WARNINGS', '-Itests/gfx-stubs', '-Iinclude', '-I' + str(header.parent),
                    '-I' + str(gfx), '-include', str(ROOT / 'tests/host/TestSupport.h'), '-include', str(header),
                    str(ROOT / 'tests/host/GfxTablesTests.cpp'), str(gfx / 'Arduino_DataBus.cpp'),
                    '-o', str(executable)], cwd=ROOT, check=True)
    subprocess.run([str(executable)], cwd=ROOT, check=True)


def display_test(compiler, soak_days=0):
    host = ROOT / 'tools/host-exact'
    gfx = ROOT / '.pio/libdeps/esp12e/GFX Library for Arduino/src'
    if not gfx.is_dir():
        raise SystemExit('Build the firmware first to install the GFX library needed by the display test.')
    executable = BUILD / ('DisplayTests.exe' if os.name == 'nt' else 'DisplayTests')
    sources = [host / 'run_display_manager_host.cpp', gfx / 'Arduino_G.cpp', gfx / 'Arduino_GFX.cpp',
               gfx / 'canvas/Arduino_Canvas_Indexed.cpp', ROOT / 'tests/host/AllocationTracker.cpp']
    sources += [ROOT / 'src/display' / name for name in
                ('DisplayManager.cpp', 'ClockDashboardScene.cpp', 'ClockDigitFont.cpp', 'UiTextFont.cpp')]
    subprocess.run([compiler, '-std=c++20', '-O2', '-D_CRT_SECURE_NO_WARNINGS', '-DHOST_EXACT=1',
                    '-DFIRMWARE_HOST_TEST=1', '-include', str(host / 'pgmspace.h'),
                    '-I' + str(host), '-I' + str(gfx), '-Iinclude',
                    *map(str, sources), '-o', str(executable)], cwd=ROOT, check=True)
    subprocess.run([str(executable), '--preset', 'clear', '--soak-days', str(soak_days),
                    '--output', str(BUILD / 'display.bmp')], cwd=ROOT, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--display-only', action='store_true')
    parser.add_argument('--display-soak', action='store_true', help='Track production display allocations over 65 simulated days')
    args = parser.parse_args()
    BUILD.mkdir(parents=True, exist_ok=True)
    # Compiler/linker scratch files must stay in the project, including direct runs.
    os.environ['TEMP'] = str(ROOT / '.work')
    os.environ['TMP'] = str(ROOT / '.work')
    os.environ['TMPDIR'] = str(ROOT / '.work')
    compiler = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++')
    if not compiler and os.name == 'nt':
        candidate = Path('C:/Program Files/LLVM/bin/clang++.exe')
        if candidate.is_file():
            compiler = str(candidate)
    if not compiler:
        raise SystemExit('Install a C++17 host compiler (clang++ or g++), or set CXX.')
    if args.display_only or args.display_soak:
        display_test(compiler, 65 if args.display_soak else 0)
        return
    gfx_test(compiler)
    for name in ('WeatherTests', 'LoggerTests', 'NtpTests', 'RuntimeTests', 'WifiTests', 'OtaTests', 'JournalTests'):
        executable = BUILD / (name + ('.exe' if os.name == 'nt' else ''))
        subprocess.run([compiler, '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
                        '-D_CRT_SECURE_NO_WARNINGS', '-Itests/host/stubs', '-Iinclude',
                        str(ROOT / 'tests/host' / (name + '.cpp')), '-o', str(executable)],
                       cwd=ROOT, check=True)
        subprocess.run([str(executable)], cwd=ROOT, check=True)
    for script in ('ntp-handler', 'clock-handler', 'rotation-handler', 'ota-integrity', 'ota-handler', 'wifi-handler'):
        subprocess.run(['node', f'tests/{script}.test.cjs'], cwd=ROOT, check=True)
    for script in ('device-soak', 'web-assets', 'artifact-version'):
        subprocess.run([sys.executable, f'tests/{script}.test.py'], cwd=ROOT, check=True, stderr=subprocess.STDOUT)
    json_headers = ROOT / '.pio/libdeps/esp12e/ArduinoJson/src'
    if json_headers.is_dir():
        for name in ('ConfigTests', 'KmaValidationTests', 'JsonWriterTests'):
            executable = BUILD / (name + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([compiler, '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
                            '-D_CRT_SECURE_NO_WARNINGS', '-DARDUINOJSON_ENABLE_ARDUINO_STRING=1',
                            '-Itests/config-stubs', '-Iinclude', '-I' + str(json_headers),
                            '-Itests/host/stubs', '-Itools/host-exact',
                            str(ROOT / 'tests/host' / (name + '.cpp')), '-o', str(executable)], cwd=ROOT, check=True)
            subprocess.run([str(executable)], cwd=ROOT, check=True)
    else:
        raise SystemExit('Config integration tests require ArduinoJson: build the firmware, then rerun tests.')
    for name in ('OtaBackendTests', 'OtaControllerTests'):
        executable = BUILD / (name + ('.exe' if os.name == 'nt' else ''))
        subprocess.run([compiler, '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
                        '-D_CRT_SECURE_NO_WARNINGS', '-DATOMIC_FS_UPDATE', '-DARDUINOJSON_ENABLE_ARDUINO_STRING=1',
                        '-Itests/ota-stubs', '-Iinclude', '-I' + str(json_headers),
                        str(ROOT / 'tests/host' / (name + '.cpp')), '-o', str(executable)], cwd=ROOT, check=True)
        subprocess.run([str(executable)], cwd=ROOT, check=True)


if __name__ == '__main__':
    main()
