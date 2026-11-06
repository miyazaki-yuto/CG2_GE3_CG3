param([switch]$PrintOnly)
# Opens the project in the newest editor on this PC, so people who do not change C++ need
# no Visual Studio. It always runs from the project root to edit this project's Resources.
$ErrorActionPreference='Stop'
$projectRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$candidates=@()
$built=Join-Path $projectRoot 'Build/bin/x64/Development/CG2.exe'
if(Test-Path -LiteralPath $built){$candidates+=Get-Item -LiteralPath $built}
$artifacts=Join-Path $projectRoot 'Artifacts'
if(Test-Path -LiteralPath $artifacts){$candidates+=Get-ChildItem -LiteralPath $artifacts -Filter 'CG2.exe' -Recurse}
if($candidates.Count -eq 0){
    throw 'No editor was found. Ask a programmer for an Editor package and put its folder in Artifacts, or build one with Tools/Team/Build.ps1.'
}
$editor=$candidates | Sort-Object LastWriteTime -Descending | Select-Object -First 1
Write-Output ('Editor: '+$editor.FullName+' ('+$editor.LastWriteTime+')')
if($PrintOnly){return}
Start-Process -FilePath $editor.FullName -WorkingDirectory $projectRoot
