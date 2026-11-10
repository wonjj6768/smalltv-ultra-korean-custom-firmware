"""Stage LittleFS data and gzip assets without modifying source files."""
from pathlib import Path
import gzip
import shutil
import runpy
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
        shutil.copy2(source / 'config.example', stage / 'config.json')
    fingerprint = runpy.run_path(str(project / 'tools/web_assets.py'))['fingerprint_web_assets']
    result = fingerprint(stage / 'web')
    print(f'[web_assets] Content-versioned {result["references"]} references to {result["assets"]} assets')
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
