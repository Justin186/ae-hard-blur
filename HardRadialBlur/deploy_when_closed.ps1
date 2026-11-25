$ErrorActionPreference = 'Continue'

$dest = 'D:\AE2026\Adobe After Effects 2026\Support Files\Plug-ins\Effects'
$names = @('RotHardBlur', 'RadHardBlur', 'DirHardBlur', 'WhirlBlur', 'RotBlur', 'RadBlur')
$log = Join-Path $PSScriptRoot 'deploy_when_closed.log'

"waiting for AfterFX to exit..." | Out-File -FilePath $log -Encoding utf8

$deadline = (Get-Date).AddMinutes(60)
while ((Get-Date) -lt $deadline) {
    if (-not (Get-Process -Name 'AfterFX' -ErrorAction SilentlyContinue)) { break }
    Start-Sleep -Seconds 3
}

Start-Sleep -Seconds 2

foreach ($n in $names) {
    $src = Join-Path $PSScriptRoot "bin\$n.aex"
    $dst = Join-Path $dest "$n.aex"
    try {
        Copy-Item -LiteralPath $src -Destination $dst -Force
        "deployed $n at $(Get-Date -Format 'HH:mm:ss')" | Out-File -FilePath $log -Append -Encoding utf8
    } catch {
        "copy failed for ${n}: $_" | Out-File -FilePath $log -Append -Encoding utf8
    }
}
