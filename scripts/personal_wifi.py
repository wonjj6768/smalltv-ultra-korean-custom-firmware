"""Compile an ignored, local-only Wi-Fi profile for the personal environment."""
from pathlib import Path
import json
Import('env')

if env.GetProjectOption('custom_personal_wifi', 'no').lower() == 'yes':
    project = Path(env.subst('$PROJECT_DIR'))
    profile = json.loads((project / '.private/wifi.json').read_text(encoding='utf-8-sig'))
    ssid = profile.get('ssid', '')
    password = profile.get('password', '')
    if not isinstance(ssid, str) or not 1 <= len(ssid.encode('utf-8')) <= 32 or '\0' in ssid:
        raise ValueError('Personal Wi-Fi SSID must contain 1..32 UTF-8 bytes without NUL')
    if not isinstance(password, str) or (password and not 8 <= len(password.encode('utf-8')) <= 63) or '\0' in password:
        raise ValueError('Personal Wi-Fi password must be empty or contain 8..63 UTF-8 bytes without NUL')
    def literal(value):
        return '"' + ''.join(f'\\x{byte:02x}' for byte in value.encode('utf-8')) + '"'
    target = Path(env.subst('$BUILD_DIR')) / 'personal_wifi.h'
    text = '// Generated from ignored .private/wifi.json. Do not publish.\n#pragma once\n'
    text += f'static const char PERSONAL_WIFI_SSID[] = {literal(ssid)};\n'
    text += f'static const char PERSONAL_WIFI_PASSWORD[] = {literal(password)};\n'
    text += 'static const char PERSONAL_WIFI_IMAGE_MARKER[] = "SMALLTV_PERSONAL_WIFI_V1";\n'
    if not target.exists() or target.read_text(encoding='ascii') != text:
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(text, encoding='ascii')
    env.Append(CPPPATH=[str(target.parent)], CPPDEFINES=['SMALLTV_PERSONAL_WIFI'])
    print('[personal_wifi] Local Wi-Fi profile enabled; credentials are not logged')
