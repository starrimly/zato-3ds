$root = (Resolve-Path "$PSScriptRoot/..").Path
& "$env:ProgramFiles\Docker\Docker\resources\bin\docker.exe" run --rm -v "${root}:/work" -w /work devkitpro/devkitarm:latest bash scripts/verify_vm.sh
exit $LASTEXITCODE
