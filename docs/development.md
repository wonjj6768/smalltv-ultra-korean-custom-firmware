# 개발 메모

이 문서는 개발할 때 반복해서 쓰는 명령과 코드 위치만 정리합니다. 설치 절차는 [플래싱 가이드](flash-guide.md), 공개 안내는 [README](../README.md)를 기준으로 합니다.

## 빌드

Windows에서는 프로젝트 내부에 Python 환경과 PlatformIO 도구를 설치하는 명령을 권장합니다. Python 3.12, 호스트 C++ 컴파일러(LLVM/clang++ 또는 g++), Node.js가 필요합니다.

```powershell
powershell -ExecutionPolicy Bypass -File tools/build.ps1 -Task All
```

테스트, 메인·파일시스템·브릿지 빌드, 패키징까지 실행합니다. 산출물과 검증 로그는 `outputs/`, 로컬 도구는 `.tools/`, 임시 파일은 `.work/`에 저장합니다. `-Task Test`, `Firmware`, `Filesystem`, `Bridge`로 개별 실행할 수 있습니다. 검증 범위와 실기기 확인 절차는 [장기 운전 검증](stability-validation.md)을 참고하세요.

개인용 고정 Wi-Fi는 Git에서 제외한 `.private/wifi.json`에 `ssid`와 `password`를 지정하고 `-Task Personal`로 빌드합니다. 일반용 환경 `esp12e`에는 이 값이 포함되지 않습니다. 개인용 환경은 `esp12e-personal`이며, 개인용 패키지의 `firmware.bin`과 디버그 ELF도 이 환경에서 선택합니다. 개인용 파일을 공개 릴리즈에 올리지 않습니다.

`scripts/embed_ota_assets.py`는 복구 HTML·무결성 검사·업로드 클라이언트를 펌웨어에 넣습니다. 이 자산을 수정하면 펌웨어도 다시 빌드해야 합니다. `tools/verify_artifacts.py --personal`은 최종 SHA·펌웨어 CRC·gzip·LittleFS 크기·OTA 공간·내장 자산과 개인/일반 프로필 분리를 확인합니다.

```sh
py -m platformio run
py -m platformio run --target buildfs
py -m platformio run -d tools/bridge-firmware
```

생성 파일:

- `.pio/build/esp12e/firmware.bin`
- `.pio/build/esp12e/littlefs.bin`
- `tools/bridge-firmware/.pio/build/esp12e-bridge/firmware.bin`

`scripts/gfx_flash_tables.py`는 GFX 1.6.9의 데이터 버스 소스 한 개에 빌드 폴더의 대체 헤더를 적용합니다. `tools/gfx_flash_tables.py`가 원본 표의 숫자를 유지한 채 플래시 접근자로 감싸며, 라이브러리 원본은 그대로 둡니다. 버전이나 입력 헤더가 바뀌면 어댑터와 전체 색상 동등성 테스트를 검토해야 합니다. `ram_guard.py`는 정적 RAM과 링크된 표의 플래시 주소를 확인합니다.

`scripts/bootloader.py`는 설치된 SDK를 수정하지 않고 빌드 폴더에서 eboot를 다시 빌드해 메인·브릿지 이미지에 포함합니다. `tools/bootloader.py`는 ESP8266 Arduino 3.1.2의 원본 SHA-256을 확인하고, 파일시스템 복사 후 프로그램 시작 주소를 0으로 지정합니다. watchdog 재활성화도 ROM API의 인자를 전달합니다. `python tools/test_bootloader.py`는 패키징된 실제 이미지와 SDK gzip 해제기를 사용해 원본의 잘못된 부팅 주소를 재현하고, 수정본의 복사·부팅 주소·설정 저널 보존·복사 실패 후 프로그램 복귀를 검사합니다. 최종 이미지 검증은 수정된 부트로더 식별자도 확인합니다.

## 웹 UI

- 소스 위치: `data/web`
- LittleFS 빌드 시 `scripts/gzip_web_assets.py`가 `.pio/build/esp12e/littlefs-data`에 복사본과 gzip 파일을 생성합니다. 소스 `data/`는 변경하지 않습니다. `config.json`이 없으면 `config.example`을 빌드 복사본에서 사용합니다.
- 빌드 복사본의 HTML에는 로컬 JS·CSS 내용의 SHA-256으로 `v` 주소를 자동 생성합니다. 같은 날 같은 크기로 파일을 수정해도 이전 브라우저 캐시를 사용하지 않으며, 내용이 같으면 기존 캐시를 재사용합니다. 수동 날짜 버전을 올릴 필요는 없습니다. 최종 이미지 검증은 LittleFS를 임시로 풀어 실제 파일과 URL 버전이 일치하는지도 확인합니다.
- 웹 UI를 수정했으면 `py -m platformio run --target buildfs` 후 `littlefs.bin`을 기기에 올립니다.

## 날씨

날씨는 기상청 APIHub만 사용합니다.

- 현재 칸: 초단기실황 `getUltraSrtNcst`
- 이후 예보 칸: 초단기예보 `getUltraSrtFcst`
- 오늘 최고기온: 단기예보 `getVilageFcst`의 `TMX`
- API 키는 웹 UI에서 사용자가 직접 입력합니다.
- 개인 API 키를 커밋하지 않습니다.

관련 코드:

- `src/weather/`
- `src/config/`
- `data/web/`

## 디스플레이

- 디스플레이 레이아웃: `src/display/DisplayManager.cpp`
- 숫자 폰트: `src/display/ClockDigitFont.cpp`
- 한국어 UI 폰트: `src/display/UiTextFont.cpp`
- 날씨 아이콘: `data/weather-icons`

호스트 렌더러:

```powershell
powershell -ExecutionPolicy Bypass -File tools/host-exact/build-and-run.ps1 -Preset clear
```

프리셋:

- `clear`
- `rain`
- `fog`
- `aq-korea`
- `fallback-text`

실제 화면의 장기 객체 수명 검증은 `python tools/run-tests.py --display-soak`로 실행합니다. 7일 준비 후 65일의 분 단위 갱신·날짜 변경·`millis()` 넘침을 진행하고 C++ 할당이 계속 늘지 않는지 확인합니다. 추적기는 호스트 테스트에만 연결됩니다.

## 폰트

- 시계 숫자는 포함된 `Rajdhani-Bold.ttf`를 사용합니다.
- 한국어 UI 폰트는 생성된 `src/display/UiTextFont.cpp`를 커밋해 둡니다.
- 한국어 폰트를 재생성할 때는 `Noto Sans KR`만 사용합니다.

## 주요 기기 엔드포인트

- `http://<device-ip>/index.html`
- `http://<device-ip>/update.html`
- `http://<device-ip>/legacyupdate`
- `http://<device-ip>/api/v1/weather/config`
- `http://<device-ip>/api/v1/weather/status`
- `http://<device-ip>/api/v1/weather/refresh`
- `http://<device-ip>/api/v1/system/health`
- `http://<device-ip>/api/v1/display/brightness`
- `http://<device-ip>/api/v1/ota/fw`
- `http://<device-ip>/api/v1/ota/fs`
