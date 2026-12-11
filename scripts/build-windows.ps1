param(
    [Parameter(Mandatory = $true)][string]$QtPrefix,
    [Parameter(Mandatory = $true)][string]$VcpkgRoot,
    [string]$BuildDirectory = "build-windows",
    [string]$InstallDirectory = "build-windows/package"
)
$ErrorActionPreference = "Stop"
$Project = Split-Path $PSScriptRoot -Parent
$Toolchain = Join-Path $VcpkgRoot "scripts/buildsystems/vcpkg.cmake"
$Build = Join-Path $Project $BuildDirectory
$Install = Join-Path $Project $InstallDirectory

cmake -S $Project -B $Build -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=$QtPrefix" "-DCMAKE_TOOLCHAIN_FILE=$Toolchain" "-DVCPKG_TARGET_TRIPLET=x64-windows" "-DUNITODO_SERVER=OFF"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
cmake --build $Build --config Release --parallel
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
ctest --test-dir $Build -C Release --output-on-failure
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
cmake --install $Build --config Release --prefix $Install
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$RuntimeFolder = Join-Path $Build "vcpkg_installed/x64-windows/bin"
Copy-Item (Join-Path $RuntimeFolder "*.dll") (Join-Path $Install "bin") -Force
Write-Output "Installed desktop and CLI in $Install\bin"
