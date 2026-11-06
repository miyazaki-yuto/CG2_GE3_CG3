param([switch]$Gpu)
$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'TestBehaviors.ps1') -Gpu:$Gpu
if ($LASTEXITCODE) { exit $LASTEXITCODE }
