param([string]$Configuration='Development')
# Opens the game's startup scene and loads every scene in the game. Run before putting engine
# changes on main, so a save format change cannot strand the team's scenes.
$ErrorActionPreference='Stop'
$projectRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$editor=Join-Path $projectRoot ('Build/bin/x64/'+$Configuration+'/CG2.exe')
if(!(Test-Path -LiteralPath $editor)){throw ('Build '+$Configuration+' first: ./Tools/Team/Build.ps1 -Configuration '+$Configuration+' -SkipValidation')}
$report=Join-Path $projectRoot '.local/Validation/SceneCheck.txt'
if(Test-Path -LiteralPath $report){Remove-Item -LiteralPath $report}
$process=Start-Process -FilePath $editor -ArgumentList '--check-scenes' -WorkingDirectory $projectRoot -PassThru
$handle=$process.Handle
if(!$process.WaitForExit(600000)){Stop-Process -Id $process.Id -Force;throw 'The scene check did not finish within 10 minutes.'}
if(Test-Path -LiteralPath $report){Get-Content -LiteralPath $report -Encoding UTF8}
if($process.ExitCode -ne 0){throw ('The scene check failed with exit code '+$process.ExitCode+'.')}
if(!(Test-Path -LiteralPath $report)){throw 'The scene check wrote no report.'}
Write-Output 'Every scene loaded.'
