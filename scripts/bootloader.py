"""Repack main and bridge firmware with the locally built, pinned eboot fix."""
from pathlib import Path
import runpy
import subprocess
Import('env')

project = Path(env.subst('$PROJECT_DIR')).resolve()
repository = next(path for path in (project, *project.parents)
                  if (path / 'tools/bootloader.py').is_file())
framework = Path(env.PioPlatform().get_package_dir('framework-arduinoespressif8266'))
toolchain = Path(env.PioPlatform().get_package_dir('toolchain-xtensa'))
output = Path(env.subst('$BUILD_DIR')).resolve() / 'bootloader'
module = runpy.run_path(str(repository / 'tools/bootloader.py'))


def compile_bootloader(source, target, env):
    module['build'](framework, toolchain, output)


sources = [repository / 'tools/bootloader.py']
sources += [path for path in (framework / 'bootloaders/eboot').iterdir()
            if path.suffix in ('.c', '.h', '.ld')]
sources += list((framework / 'tools/sdk/uzlib/src').glob('*.[ch]'))
sources += [framework / 'tools/sdk/include/spi_flash_geometry.h', framework / 'package.json']
bootloader = env.Command(str(output / 'eboot.elf'), list(map(str, sources)),
                         env.VerboseAction(compile_bootloader, 'Building scoped SmallTV bootloader'))
binary = env.subst('$BUILD_DIR/${PROGNAME}.bin')
env.Depends(binary, bootloader)
env.Depends(binary, str(repository / 'scripts/bootloader.py'))


def repack(source, target, env):
    image = Path(str(target[0])).resolve()
    application = env.subst('$BUILD_DIR/${PROGNAME}.elf')
    subprocess.run([env.subst('$PYTHONEXE'), str(framework / 'tools/elf2bin.py'),
                    '--eboot', str(output / 'eboot.elf'), '--app', application,
                    '--flash_mode', env.subst('$BOARD_FLASH_MODE'),
                    '--flash_freq', env.subst('${__get_board_f_flash(__env__)}'),
                    '--flash_size', env.subst('${__get_flash_size(__env__)}'),
                    '--path', str(toolchain / 'bin'), '--out', str(image)], check=True)
    if module['MARKER'] not in image.read_bytes()[:4096]:
        raise RuntimeError('The fixed bootloader is missing from the firmware image')


env.AddPostAction(binary, env.VerboseAction(repack, 'Packing verified SmallTV bootloader'))
