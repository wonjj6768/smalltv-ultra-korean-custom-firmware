"""Reject stale binaries even when buildfs has updated the version header."""
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import package
from verify_artifacts import verify_firmware_version


class ArtifactVersionTests(unittest.TestCase):
    def test_matching_image_version(self):
        version = 'v2026.07.13.1-11-gb3efe430'
        self.assertEqual(verify_firmware_version(b'other data\0' + version.encode() + b'\0tail', version), version)

    def test_old_dev_and_unterminated_versions_rejected(self):
        version = 'v2026.07.13.1-11-gb3efe430'
        for image in (b'v2026.07.13.1-10-g21236e53\0',
                      version.encode() + b'-dev\0', version.encode(), b''):
            with self.subTest(image=image), self.assertRaisesRegex(SystemExit, 'image version differs'):
                verify_firmware_version(image, version)

    def test_new_header_does_not_accept_old_image_or_replace_outputs(self):
        work = ROOT / '.work'
        work.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='package-version-', dir=work) as temporary:
            root = Path(temporary).resolve()
            self.assertTrue(root.is_relative_to(work.resolve()) and root != work.resolve())
            (root / 'include').mkdir()
            (root / 'include/project_version.h').write_text('#define PROJECT_VER "new-checkout"\n', encoding='utf-8')
            (root / 'old.bin').write_bytes(b'old-checkout\0')
            output = root / 'outputs'
            (output / 'verification').mkdir(parents=True)
            report = output / 'verification/artifact-integrity.json'
            report.write_bytes(b'previous verified package')
            firmware = output / 'firmware.bin'
            firmware.write_bytes(b'previous firmware')
            with patch.object(package, 'ROOT', root), patch.object(package, 'OUTPUT', output), \
                 patch.object(package, 'FILES', {'firmware.bin': 'old.bin'}), \
                 patch.object(package, 'checkout_version', return_value='new-checkout'), \
                 patch.object(sys, 'argv', ['package.py']):
                with self.assertRaisesRegex(SystemExit, 'image version differs'):
                    package.main()
            self.assertEqual(firmware.read_bytes(), b'previous firmware')
            self.assertEqual(report.read_bytes(), b'previous verified package')


if __name__ == '__main__':
    unittest.main()
