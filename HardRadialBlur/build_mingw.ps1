$ErrorActionPreference = 'Stop'

$root    = $PSScriptRoot
$sdk     = 'D:\AE2026\AE_SDK\Examples'
$mg      = 'D:\gcc\mingw64\bin'
$build   = Join-Path $root 'build_mingw'
$binDir  = Join-Path $root 'bin'

New-Item -ItemType Directory -Force -Path $build, $binDir | Out-Null

$gpp     = Join-Path $mg 'g++.exe'
$windres = Join-Path $mg 'windres.exe'
$pipltool = Join-Path $sdk 'Resources\PiPLtool.exe'

$incs = @("-I$sdk\Headers", "-I$sdk\Headers\SP", "-I$sdk\Util", "-I$sdk\Resources")

# 1. compile effect
& $gpp -std=c++17 -O2 -c -DMSWindows -DWIN32 -D_WINDOWS @incs (Join-Path $root 'HardRadialBlur.cpp') -o (Join-Path $build 'hrb.o')
if ($LASTEXITCODE -ne 0) { throw 'C++ compile failed' }

# 2. PiPL
& $gpp -x c++ -E -P -DMSWindows "-I$sdk\Headers" (Join-Path $root 'HardRadialBlurPiPL.r') -o (Join-Path $build 'hrb.rr')
if ($LASTEXITCODE -ne 0) { throw 'PiPL preprocess failed' }

& $pipltool (Join-Path $build 'hrb.rr') (Join-Path $build 'hrb.rrc')
if (-not (Test-Path (Join-Path $build 'hrb.rrc'))) { throw 'PiPLtool failed' }

& $gpp -x c++ -E -P -DMSWindows (Join-Path $build 'hrb.rrc') -o (Join-Path $build 'hrb.rc')
if ($LASTEXITCODE -ne 0) { throw 'PiPL rc preprocess failed' }

# some numeric literals come out of PiPLtool without a trailing comma; windres rejects that
$rcPath = Join-Path $build 'hrb.rc'
$fixed = foreach ($line in Get-Content $rcPath) {
    if ($line -match '^\s*(0x[0-9A-Fa-f]+|\d+)L\s*$') { "$line," } else { $line }
}
Set-Content -Path $rcPath -Value $fixed -Encoding ASCII

& $windres -i $rcPath -o (Join-Path $build 'pipl.o')
if ($LASTEXITCODE -ne 0) { throw 'windres failed' }

# 3. link
& $gpp -shared -O2 -o (Join-Path $binDir 'HardRadialBlur.aex') `
    (Join-Path $build 'hrb.o') (Join-Path $build 'pipl.o') `
    '-static' '-static-libgcc' '-static-libstdc++' '-Wl,--no-undefined' '-lm'
if ($LASTEXITCODE -ne 0) { throw 'link failed' }

Write-Host ("OK -> " + (Join-Path $binDir 'HardRadialBlur.aex'))
