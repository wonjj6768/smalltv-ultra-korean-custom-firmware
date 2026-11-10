"""Unpack the final LittleFS image and verify its browser cache versions."""
from pathlib import Path
import argparse
import json
import os
import subprocess
import tempfile
from web_assets import verify_extracted

ROOT = Path(__file__).resolve().parents[1]


def verify_web_filesystem(image):
    image = Path(image).resolve()
    if not image.is_relative_to(ROOT) or image.stat().st_size != 2072576:
        raise ValueError('Expected a project-local 2MB LittleFS image')
    core = Path(os.environ.get('PLATFORMIO_CORE_DIR', ROOT / '.tools/platformio')).resolve()
    tool = core / 'packages/tool-mklittlefs' / ('mklittlefs.exe' if os.name == 'nt' else 'mklittlefs')
    work = ROOT / '.work'
    work.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='verify-web-', dir=work) as temporary:
        extracted = Path(temporary).resolve()
        if not extracted.is_relative_to(work) or extracted == work:
            raise ValueError('Extraction must stay inside project scratch space')
        # The bundled Windows mklittlefs prefixes output paths with './'. Use
        # a project-relative POSIX path so it never produces './C:\\...'.
        result = subprocess.run([str(tool), '-u', extracted.relative_to(ROOT).as_posix(),
                                 '-b', '8192', '-p', '256', '-s', '2072576',
                                 image.relative_to(ROOT).as_posix()], cwd=ROOT, timeout=45,
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if result.returncode:
            detail = (result.stdout + result.stderr).decode('utf-8', errors='replace')[-2000:]
            raise RuntimeError(f'Could not unpack final LittleFS image: {detail}')
        web = extracted / 'web'
        for page in (ROOT / 'data/web').rglob('*.html'):
            if not (web / page.relative_to(ROOT / 'data/web')).is_file():
                raise ValueError(f'Missing packaged page: {page.name}')
        return verify_extracted(web)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path, nargs='?', default=ROOT / 'outputs/littlefs.bin')
    args = parser.parse_args()
    print(json.dumps(verify_web_filesystem(args.image)))
