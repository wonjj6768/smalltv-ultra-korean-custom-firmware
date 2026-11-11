# 플래싱 가이드

이 문서는 설치와 복구 절차만 다룹니다. 기능 소개, API 키 설정, 라이선스 정보는 [README](../README.md)를 기준으로 관리합니다.

## 준비 파일

[최신 릴리즈](https://github.com/wonjj6768/smalltv-ultra-korean-custom-firmware/releases/latest)에서 아래 파일을 받습니다.

- `bridge-firmware.bin`
- `firmware.bin`
- `littlefs.bin`
- `littlefs.bin.gz` (웹 OTA용)
- `SHA256SUMS.txt`

## 순정 펌웨어에서 설치

순정 OTA 페이지는 메인 `firmware.bin`을 직접 받지 못합니다. 이 경로에서는 브릿지 펌웨어가 필수입니다.

1. 순정 OTA 페이지에서 `bridge-firmware.bin`을 업로드합니다.
2. 재부팅 후 `GeekMagic` AP에 접속합니다.
3. 브라우저에서 `http://192.168.4.1/bridgeupdate`를 엽니다.
4. `firmware.bin`을 업로드합니다.
5. 재부팅 후 기기 웹 UI를 엽니다.
6. `/legacyupdate`에서 LittleFS 항목을 선택해 `littlefs.bin.gz`를 업로드합니다.

## 커스텀 펌웨어에서 업데이트

이미 이 펌웨어가 설치되어 있으면 기기 웹 UI에서 업데이트합니다.

- 일반 업데이트: `http://<device-ip>/update.html`
- 레거시 업데이트: `http://<device-ip>/legacyupdate`

`firmware.bin`을 먼저 업데이트하고 재부팅 확인을 기다립니다. 이후 LittleFS가 바뀐 릴리즈라면 `littlefs.bin.gz`를 업데이트합니다. 새 업데이터는 raw `littlefs.bin`을 브라우저에서 압축할 수도 있습니다. 업로드·검증·재부팅 확인 중에는 브라우저 탭을 닫지 마세요.

2026년 7월 및 이전 버전에서 넘어올 때는 **펌웨어 설치와 재부팅 후 `/update.html`을 새로고침**합니다. 기존 LittleFS가 새 업데이터를 포함하지 않으면 이 주소에서 펌웨어 내장 업데이터가 열립니다. 여기서 GitHub의 `LittleFS 업데이트`를 누르거나 `littlefs.bin.gz`를 선택합니다. 새 내장 페이지는 기존 파일시스템의 JS·Alpine·브라우저 캐시에 의존하지 않습니다. GitHub 연결이 없어도 받은 파일을 직접 업로드할 수 있습니다.

공개 릴리스는 구형 업데이트 화면이 찾는 `firmware.bin`·`littlefs.bin` 파일명을 유지하고, 새 업데이터용 `littlefs.bin.gz`도 함께 제공합니다. 공개 펌웨어에는 개인 Wi-Fi SSID·비밀번호와 기상청 API 키가 포함되지 않습니다.

웹 UI가 열리지 않거나 LittleFS가 손상된 경우에도 `/legacyupdate`는 펌웨어에 내장되어 동작합니다. 이 페이지의 `LittleFS` 항목에서 `littlefs.bin.gz`를 올리면 웹 UI를 복구할 수 있습니다. 검증 전 기존 FS를 덮어쓰지 않으며 설정은 별도 저널에서 복원합니다. 공간이 부족하면 기존 이미지를 유지하고 오류를 표시합니다.

개인용 고정 Wi-Fi 빌드를 사용 중이라면 같은 개인용 `firmware.bin`으로 업데이트합니다. 공유 LittleFS는 함께 사용할 수 있습니다.

## 시리얼 직접 플래싱

웹 업데이트가 불가능할 때만 사용합니다.

- `firmware.bin` -> `0x00000000`
- `littlefs.bin` -> `0x00200000`

시리얼에는 압축되지 않은 `littlefs.bin`을 사용합니다.

## 첫 부팅

Wi-Fi가 설정되지 않았으면 AP 모드로 시작합니다.

- AP SSID: `GeekMagic`
- 비밀번호: 없음
- 설정 주소: `http://192.168.4.1/`

디스플레이에 `flash littlefs.bin` 문구가 보이거나 웹 UI가 깨져 있으면 `littlefs.bin`을 다시 업로드합니다.

## 복구 기준

- 기기가 부팅되고 IP에 접속되면 먼저 `http://<device-ip>/legacyupdate`를 시도합니다.
- 웹 UI만 깨졌으면 `/legacyupdate`의 `LittleFS` 항목으로 `littlefs.bin.gz`만 다시 올립니다.
- 펌웨어가 정상 부팅하지 않으면 시리얼 다운로드 모드로 직접 플래싱합니다.
