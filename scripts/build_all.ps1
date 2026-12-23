# Build and verify locally. Optional deployment sends the CIA only.
param(
    [switch]$SkipAudio,
    [switch]$ReuseMedia,
    [switch]$Deploy,
    [string]$N3dsHost = $env:N3DS_HOST,
    [int]$N3dsPort = 5000
)
$ErrorActionPreference = "Stop"
$Root = (Resolve-Path "$PSScriptRoot/..").Path
$DockerCmd = Get-Command docker -ErrorAction SilentlyContinue
$Docker = if ($DockerCmd) { $DockerCmd.Source } else { "$env:ProgramFiles\Docker\Docker\resources\bin\docker.exe" }
$env:PYTHONUTF8 = "1"
function Invoke-ZatoStep {
    param([string]$Program)
    & $Program @args
    $code = $LASTEXITCODE
    Write-Host ("[exit {0}] {1} {2}" -f $code, $Program, ($args -join " "))
    if ($code -ne 0) { throw "Build stopped" }
}

Push-Location $Root
try {
    New-Item -ItemType Directory -Force -Path dist | Out-Null
    Invoke-ZatoStep python tools/translate_zh.py --validate
    if (-not $ReuseMedia) { Invoke-ZatoStep python tools/tex_baker.py }
    Invoke-ZatoStep python tools/script_compiler.py
    Invoke-ZatoStep python tools/font_baker.py
    if (-not $ReuseMedia) {
        if (-not $SkipAudio) { Invoke-ZatoStep python tools/audio_baker.py }
        Invoke-ZatoStep python tools/video_baker.py --force
        Invoke-ZatoStep python tools/banner_assets.py
        Invoke-ZatoStep python tools/build_3d_banner.py --no-preview
        $cgfx = "build/pycgfx_venv/Scripts/python.exe"
        if (-not (Test-Path -LiteralPath $cgfx)) { $cgfx = "python" }
        Invoke-ZatoStep $cgfx tools/compile_banner_cgfx.py
    } else {
        Invoke-ZatoStep python tools/banner_assets.py --audio-only
    }

    & $Docker run --rm -v "$($Root):/work" -w /work devkitpro/devkitarm:latest bash -lc "make -C source_engine clean && bash scripts/docker_build_3ds.sh" *> dist/arm.log
    $code = $LASTEXITCODE
    $warnings = @(Select-String -Path dist/arm.log -Pattern 'warning:').Count
    $errors = @(Select-String -Path dist/arm.log -Pattern 'error:').Count
    Write-Host "[devkitARM] exit=$code warnings=$warnings errors=$errors"
    if ($code -ne 0 -or $warnings -or $errors) {
        Get-Content dist/arm.log -Tail 60
        throw "See dist/arm.log"
    }
    Get-Content dist/arm.log -Tail 11
    Invoke-ZatoStep ./scripts/verify_vm.ps1
    Invoke-ZatoStep python scripts/pack_cia_win.py
    Invoke-ZatoStep python tools/emit_metrics.py
    Invoke-ZatoStep python tools/verify_release.py
    if ($Deploy) {
        if (-not $N3dsHost) { throw "Pass -N3dsHost <3DS_LAN_IP> or set N3DS_HOST when using -Deploy." }
        Invoke-ZatoStep python scripts/ftp_deploy.py --host $N3dsHost --port $N3dsPort --put dist/zato-3ds.cia /cias/zato-3ds.cia
    }
} finally {
    Pop-Location
}
