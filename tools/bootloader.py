"""Build a scoped ESP8266 3.1.2 eboot fix without changing installed packages."""
from pathlib import Path
import argparse
import hashlib
import json
import os
import subprocess

ROOT = Path(__file__).resolve().parents[1]
SOURCE_SHA256 = 'c45578d32bd7d814b43685db1e9c1e7810b4784507236f68bd9ae6c168631be0'
MARKER = b'stvboot2:v%08x\n'


def replace_once(source, before, after):
    if source.count(before) != 1:
        raise RuntimeError('Unexpected eboot source; review the pinned adapter')
    return source.replace(before, after, 1)


def adapted_source(framework):
    package = json.loads((framework / 'package.json').read_text())
    if package['version'] != '3.30102.0':
        raise RuntimeError('Bootloader adapter requires ESP8266 Arduino 3.1.2')
    raw = (framework / 'bootloaders/eboot/eboot.c').read_bytes()
    if hashlib.sha256(raw).hexdigest() != SOURCE_SHA256:
        raise RuntimeError('Unexpected eboot source SHA-256')
    source = raw.decode('utf-8')
    source = replace_once(source, 'cmd.args[0] = cmd.args[1];',
                          '// SmallTV has one application at zero; a filesystem is never executable.\n'
                          '            cmd.args[0] = 0;')
    # Match the ROM watchdog API used by upstream after 3.1.2. The old no-arg
    # call passes undefined mode/timing registers after disabling the watchdog.
    source = replace_once(source, 'extern void ets_wdt_enable(void);',
                          'extern void ets_wdt_enable(uint32_t mode, uint32_t arg1, uint32_t arg2);')
    source = replace_once(source, '\n        ets_wdt_enable();',
                          '\n        ets_wdt_enable(4, 12, 12);')
    source = replace_once(source, 'ets_printf("v%08x\\n", ver);',
                          'ets_printf("stvboot2:v%08x\\n", ver);')
    return source


def write_changed(path, data):
    if not path.is_file() or path.read_bytes() != data:
        path.write_bytes(data)


def prepare(framework, output):
    framework, output = Path(framework).resolve(), Path(output).resolve()
    if not output.is_relative_to(ROOT):
        raise RuntimeError('Bootloader output must stay inside this repository')
    output.mkdir(parents=True, exist_ok=True)
    write_changed(output / 'eboot.c', adapted_source(framework).encode())
    for name in ('flash.h', 'eboot_command.h', 'eboot_command.c', 'eboot.ld', 'rom.ld', 'LICENSE'):
        write_changed(output / name, (framework / 'bootloaders/eboot' / name).read_bytes())
    return output / 'eboot.c'


def build(framework, toolchain, output):
    framework, toolchain, output = map(lambda path: Path(path).resolve(), (framework, toolchain, output))
    prepare(framework, output)
    scratch = ROOT / '.work'
    scratch.mkdir(exist_ok=True)
    process_env = dict(os.environ, TEMP=str(scratch), TMP=str(scratch), TMPDIR=str(scratch))
    suffix = '.exe' if os.name == 'nt' else ''
    cc = str(toolchain / 'bin' / ('xtensa-lx106-elf-gcc' + suffix))
    uzlib = framework / 'tools/sdk/uzlib/src'
    flags = ['-std=gnu17', '-Os', '-fcommon', '-g', '-Wall', '-Wpointer-arith',
             '-Wno-implicit-function-declaration', '-fno-inline-functions', '-nostdlib',
             '-mlongcalls', '-mno-text-section-literals', '-ffunction-sections', '-fdata-sections',
             '-free', '-fipa-pta', '-DRUNTIME_BITS_TABLES',
             '-I' + str(framework / 'tools/sdk/include'), '-I' + str(uzlib)]
    objects = []
    for source in (output / 'eboot.c', output / 'eboot_command.c', uzlib / 'tinflate.c', uzlib / 'tinfgzip.c'):
        target = output / (source.stem + '.o')
        subprocess.run([cc, *flags, '-c', str(source), '-o', str(target)], cwd=output, env=process_env, check=True)
        objects.append(str(target))
    target = output / 'eboot.elf'
    temporary = output / 'eboot.tmp.elf'
    subprocess.run([cc, '-nostdlib', '-Teboot.ld', '-Wl,--no-check-sections', '-Wl,--gc-sections',
                    '-umain', '-Wl,-Map,eboot.map', *objects, '-o', str(temporary)], cwd=output, env=process_env, check=True)
    write_changed(target, temporary.read_bytes())
    temporary.unlink()
    print('Built scoped SmallTV bootloader:', target)
    return target


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--framework', type=Path, default=ROOT / '.tools/platformio/packages/framework-arduinoespressif8266')
    parser.add_argument('--toolchain', type=Path, default=ROOT / '.tools/platformio/packages/toolchain-xtensa')
    parser.add_argument('--output', type=Path, default=ROOT / '.work/bootloader')
    args = parser.parse_args()
    os.environ['TEMP'] = os.environ['TMP'] = str(ROOT / '.work')
    build(args.framework, args.toolchain, args.output)
