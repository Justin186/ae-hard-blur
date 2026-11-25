$ErrorActionPreference = 'Stop'

$dest = 'D:\AE2026\Adobe After Effects 2026\Support Files\Plug-ins\Effects'
if (-not (Test-Path $dest)) { throw "Missing AE plug-in folder: $dest" }

$names = @('RotHardBlur', 'RadHardBlur', 'DirHardBlur', 'WhirlBlur', 'RotBlur', 'RadBlur')

foreach ($n in $names) {
    $src = Join-Path $PSScriptRoot "bin\$n.aex"
    if (-not (Test-Path $src)) { throw "Missing $src" }
    Copy-Item -LiteralPath $src -Destination (Join-Path $dest "$n.aex") -Force
    Write-Host "Installed -> $(Join-Path $dest "$n.aex")"
}

# The first, single-effect version is superseded by the six separate ones.
$old = Join-Path $dest 'HardRadialBlur.aex'
if (Test-Path $old) {
    Remove-Item -LiteralPath $old -Force
    Write-Host "Removed old HardRadialBlur.aex"
}
