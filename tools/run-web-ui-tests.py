#!/usr/bin/env python3
"""Run bundled Alpine DOM regressions with project-local, locked dependencies."""
from pathlib import Path
import hashlib
import os
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def main():
    dependencies = (ROOT / '.tools/web-ui-tests').resolve()
    work = (ROOT / '.work').resolve()
    if not dependencies.is_relative_to(ROOT) or not work.is_relative_to(ROOT):
        raise SystemExit('Web test dependencies and scratch must stay inside this project')
    node = shutil.which('node')
    npm = shutil.which('npm.cmd' if os.name == 'nt' else 'npm')
    if not node or not npm:
        raise SystemExit('Install Node.js with npm to run the display DOM regressions')
    work.mkdir(exist_ok=True)
    dependencies.mkdir(parents=True, exist_ok=True)
    for name in ('TEMP', 'TMP', 'TMPDIR'):
        os.environ[name] = str(work)
    manifests = [ROOT / 'tests/browser' / name for name in ('package.json', 'package-lock.json')]
    digest = hashlib.sha256(b''.join(path.read_bytes() for path in manifests)).hexdigest()
    marker = dependencies / '.manifest-sha256'
    if not (dependencies / 'node_modules/jsdom/package.json').is_file() or not marker.exists() or marker.read_text() != digest:
        for path in manifests:
            shutil.copyfile(path, dependencies / path.name)
        subprocess.run([npm, 'ci', '--prefix', str(dependencies), '--cache', str(work / 'npm-cache'),
                        '--ignore-scripts', '--no-audit', '--no-fund'], cwd=ROOT, check=True,
                       shell=os.name == 'nt')
        marker.write_text(digest)
    subprocess.run([node, 'tests/browser/rotation-dom.test.cjs'], cwd=ROOT, check=True)
    subprocess.run([node, 'tests/browser/release-compat.test.cjs'], cwd=ROOT, check=True)


if __name__ == '__main__':
    main()
