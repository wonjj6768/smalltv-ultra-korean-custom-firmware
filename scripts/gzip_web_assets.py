"""Stage LittleFS data and gzip assets without modifying source files."""
from pathlib import Path
import gzip
import shutil
from SCons.Script import COMMAND_LINE_TARGETS

Import("env")

EXTENSIONS = {".css", ".js", ".json", ".svg", ".txt"}
MIN_SIZE = 10 * 1024


def stage_filesystem():
    project = Path(env.subst("$PROJECT_DIR")).resolve()
    source = Path(env.subst("$PROJECT_DATA_DIR")).resolve()
    stage = (Path(env.subst("$BUILD_DIR")) / "littlefs-data").resolve()
    if not stage.is_relative_to(project / '.pio' / 'build') or stage == source:
        raise RuntimeError(f"LittleFS staging must stay inside the project build directory: {stage}")
    if stage.exists():
        shutil.rmtree(stage)
    shutil.copytree(source, stage, ignore=shutil.ignore_patterns('*.gz'))
    if not (stage / 'config.json').exists():
        shutil.copyfile(source / 'config.example', stage / 'config.json')
    for path in (stage / 'web').rglob('*'):
        if not path.is_file() or path.suffix not in EXTENSIONS:
            continue
        raw = path.read_bytes()
        if len(raw) < MIN_SIZE:
            continue
        compressed = gzip.compress(raw, compresslevel=9, mtime=0)
        if len(compressed) < len(raw):
            path.with_name(path.name + '.gz').write_bytes(compressed)
    env.Replace(PROJECT_DATA_DIR=str(stage))


if any(target in COMMAND_LINE_TARGETS for target in ('buildfs', 'uploadfs', 'uploadfsota')):
    stage_filesystem()
