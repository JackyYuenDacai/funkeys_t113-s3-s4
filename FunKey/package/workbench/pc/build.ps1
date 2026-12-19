# Build the Windows simulator and run its in-memory display tests.
$ErrorActionPreference = 'Stop'
$source = Split-Path -Parent $PSScriptRoot
$build = Join-Path $PSScriptRoot 'build'
$dist = Join-Path $PSScriptRoot 'dist'
cmake -S $source -B $build -G Ninja -DCMAKE_C_COMPILER=gcc -DCMAKE_BUILD_TYPE=Release -DWB_HOST_TEST=ON -DWB_PC=ON
if ($LASTEXITCODE) { throw 'Could not configure Workbench' }
cmake --build $build --parallel 8
if ($LASTEXITCODE) { throw 'Could not build Workbench' }
ctest --test-dir $build --output-on-failure
if ($LASTEXITCODE) { throw 'Workbench checks failed' }
New-Item -ItemType Directory -Force -Path $dist | Out-Null
Copy-Item -LiteralPath (Join-Path $build 'FunKey-Workbench.exe') -Destination $dist
Write-Output (Join-Path $dist 'FunKey-Workbench.exe')
