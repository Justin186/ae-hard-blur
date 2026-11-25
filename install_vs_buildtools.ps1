$ErrorActionPreference = 'Continue'
$log = 'D:\Documents\Trae-CN\temp_20261125_02\vs_buildtools_install.log'
Start-Transcript -Path $log -Force

Write-Host "=== 管理员: $(([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) ==="

winget install --id Microsoft.VisualStudio.2022.BuildTools -e --source winget `
  --accept-package-agreements --accept-source-agreements `
  --override "--wait --quiet --norestart --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"

Write-Host "=== winget EXITCODE=$LASTEXITCODE ==="

Stop-Transcript
