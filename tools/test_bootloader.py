"""Exercise the pinned SDK bootloader, including its actual gzip decompressor."""
from pathlib import Path
import argparse
import os
import shutil
import subprocess
from bootloader import ROOT, prepare, replace_once


def run(compiler, directory, images, baseline=False):
    framework = ROOT / '.tools/platformio/packages/framework-arduinoespressif8266'
    source = prepare(framework, directory).read_text()
    if baseline:
        source = (framework / 'bootloaders/eboot/eboot.c').read_text()
        source = source.replace('ets_wdt_enable', 'host_wdt_enable_no_args')
    # Only hardware entry/exit operations are replaced. Keep the actual eboot
    # copy loop, gzip callbacks, and complete RTC-command state machine.
    first = source.index('int load_app_from_flash_raw(')
    last = source.index('uint8_t read_flash_byte(', first)
    source = source[:first] + 'int load_app_from_flash_raw(uint32_t address) { return host_load(address); }\n\n' + source[last:]
    source = replace_once(source, '#define SWRST do { (*((volatile uint32_t*) 0x60000700)) |= 0x80000000; } while(0);',
                          '#define SWRST host_reset()')
    source = replace_once(source, 'int main()', 'int eboot_run(void)')
    source = ('void host_reset(void); int host_load(unsigned int address);\n'
              'void ets_putc(char c); int ets_printf(const char*, ...);\n' + source)
    adapted = directory / ('baseline-host.c' if baseline else 'host.c')
    adapted.write_text(source)
    uzlib = framework / 'tools/sdk/uzlib/src'
    executable = directory / (('baseline' if baseline else 'patched') + ('.exe' if os.name == 'nt' else ''))
    subprocess.run([compiler, '-std=gnu17', '-O2', '-Wall', '-Wextra', '-Werror',
                    '-Wno-unused-parameter', '-Wno-sign-compare', '-D_CRT_SECURE_NO_WARNINGS', '-DRUNTIME_BITS_TABLES',
                    '-I' + str(directory), '-I' + str(framework / 'tools/sdk/include'), '-I' + str(uzlib),
                    str(adapted), str(ROOT / 'tests/host/BootloaderTests.c'),
                    *[str(uzlib / name) for name in ('tinflate.c', 'tinfgzip.c', 'adler32.c', 'crc32.c')],
                    '-o', str(executable)], cwd=ROOT, check=True)
    subprocess.run([str(executable), *map(str, images), 'baseline' if baseline else 'patched'], cwd=ROOT, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--images', type=Path, default=ROOT / 'outputs')
    args = parser.parse_args()
    directory = ROOT / '.work/tests/bootloader'
    directory.mkdir(parents=True, exist_ok=True)
    os.environ['TEMP'] = os.environ['TMP'] = str(ROOT / '.work')
    compiler = shutil.which('clang') or shutil.which('gcc') or str(Path('C:/Program Files/LLVM/bin/clang.exe'))
    images = [args.images.resolve() / name for name in ('firmware.bin', 'littlefs.bin', 'littlefs.bin.gz')]
    if any(not image.is_file() or not image.is_relative_to(ROOT) for image in images):
        raise SystemExit('Build and package the images inside this repository first')
    run(compiler, directory, images, baseline=True)
    run(compiler, directory, images)


if __name__ == '__main__':
    main()
