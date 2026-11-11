# 릴리즈 체크리스트

GitHub 공개 릴리즈를 만들기 전 확인용 문서입니다. 설치 설명은 [README](../README.md)와 [플래싱 가이드](flash-guide.md)에서만 관리합니다.

## 1. 릴리즈 전 확인

- 작업트리가 깨끗한지 확인합니다.
- README 미리보기 이미지가 현재 화면과 맞는지 확인합니다.
- 개인 기상청 API 키가 커밋되지 않았는지 확인합니다.
- 공개 릴리즈에는 기본 `esp12e` 이미지만 사용하며 개인용 Wi-Fi 프로필·비밀번호를 포함하지 않습니다.
- 개인용 결과물이 있는 작업 폴더에서는 공개 결과물을 `tools/package.py --output outputs/public-release`로 별도 보관합니다.
- 디스플레이, 웹 UI, 업데이트 경로를 실제 기기에서 한 번 확인합니다.
- `tools/run-tests.py`와 `tools/run-tests.py --display-only`를 통과시키고 [장기 운전 검증](stability-validation.md)의 실기기 미검증 항목을 릴리즈 설명에 명시합니다.
- LittleFS가 비어 있거나 마운트되지 않은 상태에서 `/legacyupdate` 복구 페이지가 열리는지 확인합니다.

```sh
git status --short
```

## 2. 로컬 빌드

```sh
py -m platformio run
py -m platformio run --target buildfs
py -m platformio run -d tools/bridge-firmware
```

## 3. 미리보기 이미지

디스플레이 레이아웃이 바뀐 경우에만 갱신합니다.

```powershell
powershell -ExecutionPolicy Bypass -File tools/host-exact/build-and-run.ps1 -Preset clear -Output artifacts/output/dashboard-preview-clear.bmp
powershell -ExecutionPolicy Bypass -File tools/host-exact/build-and-run.ps1 -Preset rain -Output artifacts/output/dashboard-preview-rain.bmp
powershell -ExecutionPolicy Bypass -File tools/host-exact/build-and-run.ps1 -Preset aq-korea -Output artifacts/output/dashboard-preview-air.bmp
```

BMP를 PNG로 변환해서 아래 파일을 교체합니다.

- `.github/assets/dashboard-preview-clear.png`
- `.github/assets/dashboard-preview-rain.png`
- `.github/assets/dashboard-preview-air.png`

## 4. 커밋과 푸시

```sh
git add README.md docs .github/assets
git commit -m "Prepare release"
git push origin HEAD:main
```

문서만 바뀐 경우 새 바이너리 릴리즈는 만들지 않아도 됩니다.

## 5. 태그 릴리즈

태그를 푸시하면 GitHub Actions가 릴리즈 파일을 빌드하고 업로드합니다.

```sh
git tag vYYYY.MM.DD HEAD
git push origin refs/tags/vYYYY.MM.DD
```

생성되는 릴리즈 파일:

- `bridge-firmware.bin`
- `firmware.bin`
- `littlefs.bin`
- `littlefs.bin.gz`
- `SHA256SUMS.txt`

태그는 기존 업데이터가 인식하는 `vYYYY.MM.DD` 형식을 사용합니다. 구형 화면용 raw `littlefs.bin`과 새 화면용 gzip을 모두 유지하고, 펌웨어 설치 후 `/update.html` 새로고침 → LittleFS 설치 순서를 릴리스 설명에 적습니다. 공개 전 실제 이전 버전의 릴리스 검색과 내장 업데이터를 `tools/run-web-ui-tests.py`로 검사합니다.

## 6. 릴리즈 검증

```sh
gh run list --repo wonjj6768/smalltv-ultra-korean-custom-firmware --limit 4
gh release view vYYYY.MM.DD --repo wonjj6768/smalltv-ultra-korean-custom-firmware --json tagName,url,assets,targetCommitish
git ls-remote origin refs/heads/main refs/tags/vYYYY.MM.DD
```

실기기 확인:

- 웹 UI 접속
- `firmware.bin` 업데이트
- `littlefs.bin` 업데이트
- `/legacyupdate`의 `FileSystem` 항목을 통한 `littlefs.bin` 복구
- 기상청 API 키 저장과 검증
- 지역 저장 후 디스플레이 날씨 갱신
