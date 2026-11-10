"""Embed recovery assets so a failed/missing filesystem cannot remove the updater."""
from pathlib import Path
Import('env')

project = Path(env.subst('$PROJECT_DIR'))
target = project / 'include/generated/ota_assets.h'
parts = ['// Generated from data/web; do not edit.\n#pragma once\n#include <pgmspace.h>\n']
for name, relative in [('OTA_RUNTIME_JS', 'js/otaIntegrity.js'), ('OTA_UPLOAD_JS', 'js/otaUploadHandler.js'),
                       ('OTA_RECOVERY_HTML', 'recovery.html')]:
    content = (project / 'data/web' / relative).read_text(encoding='utf-8')
    if ')SmallTVOTA"' in content:
        raise ValueError('Recovery asset contains the C++ raw string delimiter')
    parts.append(f'static const char {name}[] PROGMEM = R"SmallTVOTA({content})SmallTVOTA";\n')
text = ''.join(parts)
if not target.exists() or target.read_text(encoding='utf-8') != text:
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(text, encoding='utf-8')
