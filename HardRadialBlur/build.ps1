$ErrorActionPreference = 'Stop'

# Locate a VS installation that ships the C++ toolset.
$root = $null

$vswhere = 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe'
if (Test-Path $vswhere) {
    $p = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($p) { $root = $p }
    if (-not $root) {
        $p = & $vswhere -latest -products * -property installationPath
        if ($p) { $root = $p }
    }
}

if (-not $root) {
    $cl = Get-ChildItem 'C:\Program Files (x86)\Microsoft Visual Studio\2022\*\VC\Tools\MSVC\*\bin\Hostx64\x64\cl.exe' -ErrorAction SilentlyContinue |
          Select-Object -First 1
    if ($cl) { $root = ($cl.FullName -split '\\VC\\')[0] }
}

if (-not $root) { throw 'No Visual Studio / MSVC toolchain found.' }

$vcvars = Join-Path $root 'VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path $vcvars)) { throw "Missing vcvars64.bat: $vcvars" }

$proj = Join-Path $PSScriptRoot 'Win\HardRadialBlur.vcxproj'

# One binary per effect, matching HRB_EFFECT in HrbCore.h.
$effects = @(
    @{ Id = 1; Name = 'RotHardBlur' },
    @{ Id = 2; Name = 'RadHardBlur' },
    @{ Id = 3; Name = 'DirHardBlur' },
    @{ Id = 4; Name = 'WhirlBlur'   },
    @{ Id = 5; Name = 'RotBlur'     },
    @{ Id = 6; Name = 'RadBlur'     }
)

Write-Host "VS:      $root"
Write-Host "Project: $proj"

foreach ($e in $effects) {
    Write-Host "--- building $($e.Name) (HRB_EFFECT=$($e.Id))"
    cmd /c "call `"$vcvars`" >nul && msbuild `"$proj`" /p:Configuration=Release /p:Platform=x64 /p:HrbEffectId=$($e.Id) /p:HrbName=$($e.Name) /m /v:minimal"
    if ($LASTEXITCODE -ne 0) { throw "Build failed for $($e.Name), exit=$LASTEXITCODE" }
}

foreach ($e in $effects) {
    $aex = Join-Path $PSScriptRoot "bin\$($e.Name).aex"
    if (-not (Test-Path $aex)) { throw "No .aex produced: $aex" }

    # The PiPL points at "EffectMain"; without the export AE refuses to load the plugin.
    $exp = cmd /c "call `"$vcvars`" >nul && dumpbin /exports `"$aex`" | findstr /C:EffectMain"
    if (-not $exp) { throw "EffectMain is not exported from $aex" }

    Write-Host "OK -> $aex"
}
