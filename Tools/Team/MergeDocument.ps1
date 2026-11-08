param([string]$Base,[string]$Ours,[string]$Theirs)
# The Git merge driver for scenes, prefabs and the project file. Tools/Team/Setup.ps1 registers it.
# Combines edits by object. What cannot be combined becomes ordinary conflict markers, so the
# person merging sees the usual Git conflict. Exit code 0 is merged and 1 is a conflict.
$projectRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$basePath=(Resolve-Path -LiteralPath $Base).Path
$oursPath=(Resolve-Path -LiteralPath $Ours).Path
$theirsPath=(Resolve-Path -LiteralPath $Theirs).Path
$editor=@('Development','Debug') | ForEach-Object { Join-Path $projectRoot ('Build/bin/x64/'+$_+'/CG2.exe') } | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
$conflict=$false
if($editor){
    $report=Join-Path $projectRoot '.local/Merge'
    New-Item -ItemType Directory -Force -Path $report | Out-Null
    $arguments='--merge-documents "'+$basePath+'" "'+$oursPath+'" "'+$theirsPath+'"'
    $process=Start-Process -FilePath $editor -ArgumentList $arguments -WorkingDirectory $projectRoot -Wait -PassThru -WindowStyle Hidden -RedirectStandardOutput (Join-Path $report 'LastConflicts.txt')
    if($process.ExitCode -eq 0){exit 0}
    $conflict=$true
    Get-Content -LiteralPath (Join-Path $report 'LastConflicts.txt') -Encoding UTF8 | ForEach-Object { [Console]::Error.WriteLine($_) }
}
& git merge-file -L ours -L base -L theirs -- $oursPath $basePath $theirsPath
$textResult=$LASTEXITCODE
# When the editor saw a real problem, such as two objects with one ID, a clean text merge would hide it.
if($conflict -or $textResult -ne 0){exit 1}
exit 0
