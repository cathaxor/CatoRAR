$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$relDir = Join-Path $root 'build\release'
$stageDir = Join-Path $root 'dist\stage-x64'
$portDir = Join-Path $root 'dist\portable-x64'
$windeployqt = 'C:\Qt\6.8.3\msvc2022_64\bin\windeployqt.exe'
$iscc = @(
    (Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 6\ISCC.exe'),
    'C:\Program Files (x86)\Inno Setup 6\ISCC.exe',
    'C:\Program Files\Inno Setup 6\ISCC.exe'
) | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw 'Inno Setup 6 (ISCC.exe) not found.' }

Write-Output "=== 1. Staging Release x64 files ==="
if (Test-Path $stageDir) { Remove-Item $stageDir -Recurse -Force }
if (Test-Path $portDir) { Remove-Item $portDir -Recurse -Force }
New-Item -ItemType Directory -Path $stageDir, "$stageDir\translations" -Force | Out-Null

foreach ($f in @('CatoRAR.exe','catorar-cli.exe','catorar_engine.dll','CatoRARShellExt.dll')) {
    Copy-Item (Join-Path $relDir $f) $stageDir -Force
}
Copy-Item 'C:\Program Files\7-Zip\7z.dll' $stageDir -Force
Copy-Item (Join-Path $relDir 'translations\*.qm') "$stageDir\translations\" -Force
Copy-Item (Join-Path $root 'LICENSE') $stageDir -Force
Copy-Item (Join-Path $root 'THIRD_PARTY_NOTICES.md') $stageDir -Force

Write-Output "=== 2. Deploying Qt 6 runtime with windeployqt (lean footprint) ==="
& $windeployqt --release --no-translations --no-system-d3d-compiler --no-opengl-sw --no-network (Join-Path $stageDir 'CatoRAR.exe')
if ($LASTEXITCODE -ne 0) { throw "windeployqt failed ($LASTEXITCODE)" }
# Trim unused Qt runtime plugins that CatoRAR never loads (no network/touch/legacy TIFF/ICNS/TGA/WBMP)
foreach ($unused in @(
    'Qt6Network.dll',
    'tls',
    'networkinformation',
    'generic',
    'imageformats\qtiff.dll',
    'imageformats\qicns.dll',
    'imageformats\qtga.dll',
    'imageformats\qwbmp.dll'
)) {
    $uPath = Join-Path $stageDir $unused
    if (Test-Path $uPath) { Remove-Item $uPath -Recurse -Force }
}

Write-Output "=== 3. Live GUI smoke launch & startup timing ==="
$sw = [System.Diagnostics.Stopwatch]::StartNew()
$proc = Start-Process -FilePath (Join-Path $stageDir 'CatoRAR.exe') -ArgumentList '--smoke-test' -PassThru -Wait
$sw.Stop()
Write-Output "CatoRAR.exe --smoke-test exited with code $($proc.ExitCode) in $($sw.ElapsedMilliseconds) ms (includes 1200ms display hold)"
if ($proc.ExitCode -ne 0) { throw "CatoRAR.exe smoke test failed with exit code $($proc.ExitCode)" }

Write-Output "=== 4. Release CLI benchmark & cross-verification against 7-Zip ==="
$cli = Join-Path $stageDir 'catorar-cli.exe'
& $cli --version
& $cli benchmark

$qaDir = Join-Path $env:TEMP 'catorar-release-qa'
if (Test-Path $qaDir) { Remove-Item $qaDir -Recurse -Force }
New-Item -ItemType Directory -Path "$qaDir\src" -Force | Out-Null
Set-Content -Encoding UTF8 "$qaDir\src\readme.txt" "CatoRAR Release QA 2026"
Set-Content -Encoding UTF8 "$qaDir\src\বাংলা.txt" "বাংলা ইউনিকোড যাচাই"

& $cli add "$qaDir\qa.zip" "$qaDir\src" --test-after
if ($LASTEXITCODE -ne 0) { throw "CLI add zip failed" }
& $cli add "$qaDir\qa.7z" "$qaDir\src" -p "QA#2026" --encrypt aes256 --encrypt-headers --test-after
if ($LASTEXITCODE -ne 0) { throw "CLI add 7z failed" }
& $cli add "$qaDir\qa.tar.zst" "$qaDir\src" --test-after
if ($LASTEXITCODE -ne 0) { throw "CLI add tar.zst failed" }

Write-Output "--- Independent 7-Zip 26.06 verification of CatoRAR-created archives ---"
& 'C:\Program Files\7-Zip\7z.exe' t "$qaDir\qa.zip" | Select-Object -Last 6
if ($LASTEXITCODE -ne 0) { throw "7-Zip verification of qa.zip failed" }
& 'C:\Program Files\7-Zip\7z.exe' t "$qaDir\qa.7z" '-pQA#2026' | Select-Object -Last 6
if ($LASTEXITCODE -ne 0) { throw "7-Zip verification of qa.7z failed" }

# Verify RAR5 creation returns non-zero exit code (disabled)
$ErrorActionPreference = 'Continue'
& $cli add "$qaDir\nope.rar" "$qaDir\src" 2>&1 | Out-Null
$rarCode = $LASTEXITCODE
$ErrorActionPreference = 'Stop'
Write-Output "Expected non-zero exit for RAR creation: $rarCode"
if ($rarCode -eq 0) { throw "RAR creation unexpectedly succeeded!" }

Remove-Item $qaDir -Recurse -Force

Write-Output "=== 5. REA binary hardening verification on Release binaries ==="
foreach ($bin in @('CatoRAR.exe','catorar-cli.exe','catorar_engine.dll','CatoRARShellExt.dll')) {
    $p = Join-Path $stageDir $bin
    $j = (& rea.cmd inspect-binary-hardening $p --json) | ConvertFrom-Json
    $rows = @{}
    foreach ($r in $j.normalized_result.images[0].rows) { $rows[$r.property] = $r.state }
    Write-Output "$bin : ASLR=$($rows.dynamic_base), HighEntropy=$($rows.high_entropy_va), NX=$($rows.nx_compat), CFG=$($rows.guard_cf), CFG_Instr=$($rows.cfg_instrumented)"
}

Write-Output "=== 6. Building Portable Edition (CatoRAR-Portable-x64.zip) ==="
Copy-Item $stageDir $portDir -Recurse -Force
Set-Content -Encoding UTF8 (Join-Path $portDir 'portable.flag') "CatoRAR Portable Mode — settings stored locally; no persistent registry writes unless opted in."
$portZip = Join-Path $root 'dist\CatoRAR-Portable-x64.zip'
if (Test-Path $portZip) { Remove-Item $portZip -Force }
& $cli add $portZip $portDir --level 7 --test-after
if ($LASTEXITCODE -ne 0) { throw "Portable ZIP creation failed" }
& 'C:\Program Files\7-Zip\7z.exe' t $portZip | Select-Object -Last 4
if ($LASTEXITCODE -ne 0) { throw "Portable ZIP 7-Zip test failed" }

Write-Output "=== 7. Building Windows Installer (CatoRAR-Setup-x64.exe) via Inno Setup 6 ==="
& $iscc (Join-Path $root 'packaging\CatoRAR.iss')
if ($LASTEXITCODE -ne 0) { throw "Inno Setup build failed ($LASTEXITCODE)" }

Write-Output "=== 8. Final Release Artifacts & SHA-256 ==="
foreach ($art in @(
    (Join-Path $stageDir 'CatoRAR.exe'),
    (Join-Path $stageDir 'catorar-cli.exe'),
    (Join-Path $stageDir 'catorar_engine.dll'),
    (Join-Path $stageDir 'CatoRARShellExt.dll'),
    (Join-Path $root 'dist\CatoRAR-Setup-x64.exe'),
    (Join-Path $root 'dist\CatoRAR-Portable-x64.zip')
)) {
    $fi = Get-Item $art
    $h = (Get-FileHash $art -Algorithm SHA256).Hash
    Write-Output ("{0,-30} {1,12:N0} bytes  SHA256={2}" -f $fi.Name, $fi.Length, $h)
}
