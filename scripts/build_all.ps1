# One-click Z.A.T.O. 3DS Native Port Build, Package & Deploy Script
param(
    [switch]$SkipAudio,
    [switch]$Deploy,
    [string]$N3dsHost = "10.125.19.40",
    [int]$N3dsPort = 5000
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot
$Docker = "C:\Program Files\Docker\Docker\resources\bin\docker.exe"

Write-Host "=== [1/4] Baking PC Assets (Textures + Script + Banner) ===" -ForegroundColor Cyan
python "$Root\tools\tex_baker.py"
python "$Root\tools\script_compiler.py"
python "$Root\tools\banner_assets.py"
python "$Root\tools\build_3d_banner.py" --no-preview
$PyCgfxPython = "$Root\build\pycgfx_venv\Scripts\python.exe"
if (Test-Path $PyCgfxPython) {
    & $PyCgfxPython "$Root\tools\compile_banner_cgfx.py"
}
if (-not $SkipAudio) {
    python "$Root\tools\audio_baker.py"
}

Write-Host "=== [2/4] Cross-Compiling 3DS Native Engine via devkitpro/devkitarm ===" -ForegroundColor Cyan
& $Docker run --rm -v "${Root}:/work" devkitpro/devkitarm:latest bash -lc "sed -i 's/\r$//' /work/scripts/docker_build_3ds.sh && bash /work/scripts/docker_build_3ds.sh"
python "$Root\scripts\pack_cia_win.py"

if ($Deploy) {
    Write-Host "=== [3/4] Deploying to New 3DS ($N3dsHost:$N3dsPort) via ftpd ===" -ForegroundColor Cyan
    $argsList = @("$Root\scripts\ftp_deploy.py", "--host", $N3dsHost, "--port", "$N3dsPort")
    if (Test-Path "$Root\dist\zato-3ds.3dsx") {
        $argsList += @("--put", "$Root\dist\zato-3ds.3dsx", "/3ds/zato-3ds/zato-3ds.3dsx")
    }
    if (Test-Path "$Root\dist\zato-3ds.cia") {
        $argsList += @("--put", "$Root\dist\zato-3ds.cia", "/cias/zato-3ds.cia")
    }
    python @argsList
}

Write-Host "=== [4/4] Done ===" -ForegroundColor Green
