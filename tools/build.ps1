param(
    [ValidateSet('All', 'Personal', 'Test', 'Firmware', 'Filesystem', 'Bridge')]
    [string]$Task = 'All',
    [string]$Python = ''
)
$ErrorActionPreference = 'Stop'
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
Push-Location $repoRoot
$savedEnv = @{}
foreach ($name in @('TEMP','TMP','PLATFORMIO_CORE_DIR','PIP_NO_CACHE_DIR','PLATFORMIO_SETTING_ENABLE_TELEMETRY')) {
    $savedEnv[$name] = [Environment]::GetEnvironmentVariable($name, 'Process')
}
try {
    New-Item -ItemType Directory -Path '.tools','.work','outputs','outputs/verification' -Force | Out-Null
    $env:TEMP = Join-Path $repoRoot '.work'
    $env:TMP = $env:TEMP
    $env:PLATFORMIO_CORE_DIR = Join-Path $repoRoot '.tools/platformio'
    $env:PIP_NO_CACHE_DIR = '1'
    $env:PLATFORMIO_SETTING_ENABLE_TELEMETRY = 'No'
    $venvPython = Join-Path $repoRoot '.tools/venv/Scripts/python.exe'
    if (-not (Test-Path -LiteralPath $venvPython)) {
        if (-not $Python) {
            $installed = Join-Path $env:LOCALAPPDATA 'Programs/Python/Python312/python.exe'
            if (Test-Path -LiteralPath $installed) { $Python = $installed }
            else { $Python = (Get-Command python -ErrorAction Stop).Source }
        }
        & $Python -m venv .tools/venv
        if ($LASTEXITCODE -ne 0) { throw 'Could not create the project Python environment.' }
        & $venvPython -m pip install --disable-pip-version-check platformio==6.2.0
        if ($LASTEXITCODE -ne 0) { throw 'PlatformIO installation failed.' }
    }
    function Invoke-Check([string]$Name, [string[]]$Arguments) {
        $log = Join-Path $repoRoot "outputs/verification/$Name.log"
        $previousPreference = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        & $venvPython @Arguments 2>&1 | ForEach-Object { $_.ToString() } | Tee-Object -FilePath $log
        $code = $LASTEXITCODE
        $ErrorActionPreference = $previousPreference
        if ($code -ne 0) { throw "$Name failed (exit $code). See $log" }
    }
    if ($Task -in @('All','Personal','Firmware')) { Invoke-Check 'firmware-build' @('-m','platformio','run','-e','esp12e','-j','2') }
    if ($Task -eq 'Personal') { Invoke-Check 'personal-firmware-build' @('-m','platformio','run','-e','esp12e-personal','-j','2') }
    if ($Task -in @('All','Personal','Test')) { Invoke-Check 'host-tests' @('tools/run-tests.py') }
    if ($Task -in @('All','Personal','Test')) { Invoke-Check 'web-ui-tests' @('tools/run-web-ui-tests.py') }
    if ($Task -in @('All','Personal')) { Invoke-Check 'display-regressions' @('tools/run-tests.py','--display-only') }
    if ($Task -in @('All','Personal','Filesystem')) { Invoke-Check 'filesystem-build' @('-m','platformio','run','-e','esp12e','--target','buildfs') }
    if ($Task -in @('All','Personal','Bridge')) { Invoke-Check 'bridge-build' @('-m','platformio','run','-d','tools/bridge-firmware','-j','2') }
    if ($Task -eq 'All') { Invoke-Check 'package' @('tools/package.py') }
    if ($Task -eq 'Personal') { Invoke-Check 'package' @('tools/package.py','--personal') }
} finally {
    foreach ($name in $savedEnv.Keys) {
        [Environment]::SetEnvironmentVariable($name, $savedEnv[$name], 'Process')
    }
    Pop-Location
}
