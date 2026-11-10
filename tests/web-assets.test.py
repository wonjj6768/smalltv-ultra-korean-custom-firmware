import hashlib
from html.parser import HTMLParser
import importlib.util
from pathlib import Path
import tempfile
import unittest
from urllib.parse import parse_qs, urlsplit

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('web_assets', ROOT / 'tools/web_assets.py')
assets = importlib.util.module_from_spec(spec)
spec.loader.exec_module(assets)


def urls(source):
    result = []

    class Read(HTMLParser):
        def handle_starttag(self, tag, attrs):
            values = dict(attrs)
            if tag == 'script' and 'src' in values:
                result.append(values['src'])
            if tag == 'link' and 'href' in values:
                result.append(values['href'])

    Read().feed(source)
    return result


class WebAssetTests(unittest.TestCase):
    def setUp(self):
        work = ROOT / '.work'
        work.mkdir(exist_ok=True)
        temporary = tempfile.TemporaryDirectory(prefix='web-assets-', dir=work)
        self.root = Path(temporary.name).resolve()
        assert self.root.is_relative_to(work.resolve()) and self.root != work.resolve()
        self.addCleanup(temporary.cleanup)
        (self.root / 'js').mkdir()
        (self.root / 'css').mkdir()
        (self.root / 'js/client.js').write_bytes(b'const value = 1;')
        (self.root / 'css/style.css').write_bytes(b'body{color:red}')
        self.page = self.root / 'update.html'

    def rewrite(self, source):
        return assets.fingerprint_html(source, self.page, self.root)[0]

    def test_same_day_same_size_edit_changes_url(self):
        source = '<script src="./js/client.js?v=20261111"></script>'
        first = urls(self.rewrite(source))[0]
        (self.root / 'js/client.js').write_bytes(b'const value = 2;')
        second = urls(self.rewrite(source))[0]
        self.assertNotEqual(first, second)
        self.assertEqual(urlsplit(first).path, './js/client.js')
        self.assertEqual(parse_qs(urlsplit(second).query)['v'], [hashlib.sha256(b'const value = 2;').hexdigest()[:16]])

    def test_content_stays_cached_across_rebuilds(self):
        source = '<script src="js/client.js?v=old"></script>'
        rewritten = self.rewrite(source)
        self.assertEqual(rewritten, self.rewrite(rewritten))
        (self.root / 'unrelated.txt').write_text('another build')
        self.assertEqual(rewritten, self.rewrite(source))

    def test_query_fragment_entities_and_css(self):
        source = "<link href='/css/style.css?theme=dark&amp;v=old&amp;v=older#top' rel='stylesheet'>"
        result = self.rewrite(source)
        value = urlsplit(urls(result)[0])
        self.assertEqual(parse_qs(value.query)['theme'], ['dark'])
        self.assertEqual(len(parse_qs(value.query)['v']), 1)
        self.assertEqual(value.fragment, 'top')
        self.assertIn('&amp;', result)
        self.assertTrue(result.startswith("<link href='"))

    def test_comments_inline_code_and_data_attributes_unchanged(self):
        source = '''<!-- <script src="missing.js"></script> -->
<script>const text = '<script src="missing.js">';</script>
<script data-src="missing.js" src="js/client.js"></script>'''
        result = self.rewrite(source)
        self.assertIn('<!-- <script src="missing.js"></script> -->', result)
        self.assertIn("const text = '<script src=\"missing.js\">';", result)
        self.assertIn('data-src="missing.js"', result)

    def test_external_and_firmware_assets_unchanged(self):
        source = '<script src="https://cdn.example/client.js"></script><script src="//cdn.example/client.js"></script><script src="/ota-runtime.js"></script><script src="/ota-upload.js"></script>'
        self.assertEqual(source, self.rewrite(source))

    def test_multiline_unicode_self_closing_and_nested_page(self):
        (self.root / 'pages').mkdir()
        self.page = self.root / 'pages/clock.html'
        source = '한글\n<link\n  href="../css/style.css" />\n<script src="../js/client.js"></script>'
        result = self.rewrite(source)
        self.assertTrue(result.startswith('한글\n<link\n  href="'))
        self.assertEqual(len(urls(result)), 2)
        self.assertTrue(all('v=' in url for url in urls(result)))

    def test_missing_asset_and_escape_rejected(self):
        with self.assertRaises(FileNotFoundError):
            self.rewrite('<script src="missing.js"></script>')
        for path in ('../outside.js', '%2e%2e/outside.js'):
            with self.assertRaises(ValueError):
                self.rewrite(f'<script src="{path}"></script>')

    def test_staged_tree_and_unrelated_markup(self):
        source = '<p id="value">설정</p>\n<script src="js/client.js?v=old"></script>'
        self.page.write_text(source, encoding='utf-8')
        before_script = (self.root / 'js/client.js').read_bytes()
        result = assets.fingerprint_web_assets(self.root)
        self.assertEqual(result, {'pages': 1, 'references': 1, 'assets': 1})
        self.assertTrue(self.page.read_text(encoding='utf-8').startswith('<p id="value">설정</p>\n'))
        self.assertEqual(before_script, (self.root / 'js/client.js').read_bytes())
        self.assertEqual(assets.verify_extracted(self.root), {'pages': 1, 'references': 1, 'assets': 1})

    def test_final_image_check_rejects_stale_cached_script(self):
        self.page.write_text('<script src="js/client.js?v=20261111"></script>', encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'Stale packaged'):
            assets.verify_extracted(self.root)
        assets.fingerprint_web_assets(self.root)
        assets.verify_extracted(self.root)
        (self.root / 'js/client.js').write_bytes(b'const value = 2;')
        with self.assertRaisesRegex(ValueError, 'Stale packaged'):
            assets.verify_extracted(self.root)


if __name__ == '__main__':
    unittest.main()
