"""Generate an isolated flash-table header for the pinned Arduino_GFX library."""
from pathlib import Path
import hashlib
import json
import re

EXPECTED = {
    'Arduino_DataBus.h': '7dabd1133ae169152487db87930e9a6175abb8eca08a1f62cb2665f78488be6d',
    'YCbCr2RGB.h': '5b75c28bf83a8eef05a85919c08175696e9920100f4b9736a759d6b6014458b7',
}
TABLE = re.compile(r'static const (u?int16_t) (\w+)\[\] = \{([^}]+)\};')
FLASH_SYMBOLS = {'Y2I16': 512, 'CR2R16': 512, 'CR2G16': 512, 'CB2G16': 512,
                 'CB2B16': 512, 'CLIPRBE': 1410, 'CLIPGBE': 1210, 'CLIPBBE': 1624}


def verify_elf_symbols(output):
    found = set()
    for line in output.splitlines():
        fields = line.split()
        if len(fields) != 4 or fields[3] not in FLASH_SYMBOLS:
            continue
        address, size = int(fields[0], 16), int(fields[1], 16)
        name = fields[3]
        if name in found or size != FLASH_SYMBOLS[name] or not 0x40200000 <= address < address + size <= 0x40300000:
            raise RuntimeError(f'GFX table is duplicated, resized or outside flash: {name}')
        found.add(name)
    if found != FLASH_SYMBOLS.keys():
        raise RuntimeError('Missing flash-backed GFX tables in linked firmware')
    return sum(FLASH_SYMBOLS.values())


def generate(source_dir, output_dir):
    source_dir, output_dir = Path(source_dir), Path(output_dir)
    properties = (source_dir.parent / 'library.properties').read_text(encoding='utf-8')
    if 'version=1.6.9' not in properties.splitlines():
        raise RuntimeError('Review the GFX flash-table adapter before changing library version')
    sources = {}
    for name, digest in EXPECTED.items():
        content = (source_dir / name).read_text(encoding='utf-8')
        if hashlib.sha256(content.encode()).hexdigest() != digest:
            raise RuntimeError(f'GFX 1.6.9 input changed: {name}; review adapter and equivalence tests')
        sources[name] = content
    tables = []

    def replace(match):
        kind, name, values = match.groups()
        entries = [value.strip() for value in values.split(',') if value.strip()]
        parsed = [int(value, 0) for value in entries]
        low, high = (-32768, 32767) if kind == 'int16_t' else (0, 65535)
        if not parsed or min(parsed) < low or max(parsed) > high:
            raise RuntimeError(f'Invalid lookup range: {name}')
        tables.append({'name': name, 'type': kind, 'length': len(entries)})
        return f'static const SmallTvGfx::ProgmemTable<{kind}, {len(entries)}> {name} PROGMEM = {{{{{values}}}}};'

    converted, count = TABLE.subn(replace, sources['YCbCr2RGB.h'])
    if count != 11:
        raise RuntimeError('Unexpected GFX lookup-table inventory')
    converted = '#include "display/ProgmemTable.h"\n' + converted
    bus = sources['Arduino_DataBus.h'].replace('#include "YCbCr2RGB.h"', '#include "smalltv_ycbcr.h"')
    files = {'smalltv_ycbcr.h': converted, 'Arduino_DataBus.h': bus,
             'tables.json': json.dumps(tables, indent=2) + '\n'}
    output_dir.mkdir(parents=True, exist_ok=True)
    for name, content in files.items():
        target = output_dir / name
        if not target.exists() or target.read_text(encoding='utf-8') != content:
            target.write_text(content, encoding='utf-8')
    return output_dir / 'Arduino_DataBus.h'
