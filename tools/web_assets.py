"""Give staged HTML content-based local JS/CSS URLs while retaining formatting."""
import gzip
import hashlib
import html
from html.parser import HTMLParser
from pathlib import Path
import re
from urllib.parse import parse_qsl, unquote, urlencode, urlsplit, urlunsplit

FIRMWARE_ASSETS = {'/ota-runtime.js', '/ota-upload.js'}
ATTRIBUTE = re.compile(r'''(?<![\w:-])(?P<name>src|href)\s*=\s*(?P<quote>["'])(?P<url>.*?)(?P=quote)''', re.I | re.S)


def fingerprint_html(source, page, web_root, digests=None):
    web_root, page = Path(web_root).resolve(), Path(page).resolve()
    if not page.is_relative_to(web_root):
        raise ValueError('HTML must stay inside the staged web directory')
    digests = {} if digests is None else digests
    edits = []
    offsets = [0] + [match.end() for match in re.finditer('\n', source)]

    class References(HTMLParser):
        def handle_starttag(self, tag, attrs):
            attribute = {'script': 'src', 'link': 'href'}.get(tag)
            if attribute is None:
                return
            line, column = self.getpos()
            position = offsets[line - 1] + column
            for match in ATTRIBUTE.finditer(self.get_starttag_text()):
                if match['name'].lower() != attribute:
                    continue
                url = urlsplit(html.unescape(match['url']))
                if url.scheme or url.netloc or Path(url.path).suffix.lower() not in ('.js', '.css'):
                    continue
                if url.path in FIRMWARE_ASSETS:
                    continue  # Served by firmware with no-cache, independent of LittleFS.
                decoded = unquote(url.path)
                asset = ((web_root / decoded.lstrip('/')) if decoded.startswith('/') else page.parent / decoded).resolve()
                if not asset.is_relative_to(web_root):
                    raise ValueError('Local asset escapes the staged web directory')
                if not asset.is_file():
                    raise FileNotFoundError(f'Missing web asset: {url.path}')
                if asset not in digests:
                    digests[asset] = hashlib.sha256(asset.read_bytes()).hexdigest()[:16]
                query = [(key, value) for key, value in parse_qsl(url.query, keep_blank_values=True) if key != 'v']
                query.append(('v', digests[asset]))
                versioned = html.escape(urlunsplit(('', '', url.path, urlencode(query), url.fragment)), quote=True)
                edits.append((position + match.start('url'), position + match.end('url'), versioned))

    parser = References(convert_charrefs=False)
    parser.feed(source)
    parser.close()
    for start, end, replacement in reversed(edits):
        source = source[:start] + replacement + source[end:]
    return source, len(edits)


def fingerprint_web_assets(web_root):
    web_root = Path(web_root).resolve()
    digests = {}
    pages = references = 0
    for page in sorted(web_root.rglob('*.html')):
        original = page.read_text(encoding='utf-8')
        rewritten, count = fingerprint_html(original, page, web_root, digests)
        if rewritten != original:
            page.write_text(rewritten, encoding='utf-8', newline='\n')
            pages += 1
        references += count
    return {'pages': pages, 'references': references, 'assets': len(digests)}


def verify_extracted(web_root):
    """Check parsed browser URLs against bytes extracted from the final image."""
    web_root = Path(web_root).resolve()
    references = pages = 0
    assets = set()

    class Verify(HTMLParser):
        def handle_starttag(self, tag, attrs):
            nonlocal references
            attribute = {'script': 'src', 'link': 'href'}.get(tag)
            if attribute is None:
                return
            value = dict(attrs).get(attribute)
            if value is None:
                return
            url = urlsplit(value)
            if url.scheme or url.netloc or Path(url.path).suffix.lower() not in ('.js', '.css'):
                return
            if url.path in FIRMWARE_ASSETS:
                return
            decoded = unquote(url.path)
            target = ((web_root / decoded.lstrip('/')) if decoded.startswith('/') else self.page.parent / decoded).resolve()
            if not target.is_relative_to(web_root) or not target.is_file():
                raise ValueError(f'Invalid packaged asset: {url.path}')
            expected = hashlib.sha256(target.read_bytes()).hexdigest()[:16]
            versions = [value for key, value in parse_qsl(url.query) if key == 'v']
            if versions != [expected]:
                raise ValueError(f'Stale packaged asset URL: {url.path}')
            assets.add(target)
            references += 1

    for page in sorted(web_root.rglob('*.html')):
        parser = Verify()
        parser.page = page
        parser.feed(page.read_text(encoding='utf-8'))
        parser.close()
        pages += 1
    if not pages or not references:
        raise ValueError('Packaged web interface contains no local asset references')
    return {'pages': pages, 'references': references, 'assets': len(assets)}


def verify_source_assets(web_root, source_root):
    """Reject internally consistent but outdated web files and gzip variants."""
    web_root, source_root = Path(web_root).resolve(), Path(source_root).resolve()
    source_files = {path.relative_to(source_root): path for path in source_root.rglob('*')
                    if path.is_file() and path.suffix != '.gz'}
    packaged_files = {path.relative_to(web_root): path for path in web_root.rglob('*')
                      if path.is_file() and path.suffix != '.gz'}
    if source_files.keys() != packaged_files.keys():
        raise ValueError('Packaged web file list differs from the current source')
    digests = {}
    for relative, source in source_files.items():
        expected = source.read_bytes()
        if source.suffix == '.html':
            original = source.read_text(encoding='utf-8')
            rewritten, _ = fingerprint_html(original, source, source_root, digests)
            # Match staging: only rewritten pages are re-encoded with LF.
            if rewritten != original:
                expected = rewritten.encode('utf-8')
        if packaged_files[relative].read_bytes() != expected:
            raise ValueError(f'Packaged web content differs from the current source: {relative.as_posix()}')
    compressed = 0
    for asset in web_root.rglob('*.gz'):
        if not asset.is_file():
            continue
        raw = asset.with_suffix('')
        if not raw.is_file():
            raise ValueError(f'Gzip web asset has no raw file: {asset.name}')
        expected = raw.read_bytes()
        try:
            with gzip.open(asset, 'rb') as stream:
                # Bound decompression by the expected output, while reading
                # one byte past it to reject oversized/concatenated payloads.
                actual = stream.read(len(expected) + 1)
        except (OSError, EOFError) as error:
            raise ValueError(f'Invalid gzip web asset: {asset.name}') from error
        if actual != expected:
            raise ValueError(f'Gzip web asset differs from its raw file: {asset.name}')
        compressed += 1
    return {'sourceFiles': len(source_files), 'gzipAssets': compressed}
