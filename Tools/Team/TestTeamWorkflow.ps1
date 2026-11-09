# The team tools working together: the merge driver in a real Git repository, and the scene check.
$ErrorActionPreference='Stop'
$projectRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$git=(Get-Command git -ErrorAction SilentlyContinue).Source
if(!$git){$git=Join-Path $env:ProgramFiles 'Git/cmd/git.exe'}
if(!(Test-Path -LiteralPath $git)){throw 'Git is missing.'}
$env:PATH=(Split-Path $git)+';'+$env:PATH
$editor=Join-Path $projectRoot 'Build/bin/x64/Development/CG2.exe'
if(!(Test-Path -LiteralPath $editor)){throw 'Build Development first.'}
$failures=0
function Check([bool]$ok,[string]$message){ if(!$ok){Write-Output ('FAILED: '+$message);$script:failures++} }
# Native error output is expected here, and must not stop the script.
function Git { $ErrorActionPreference='Continue'; $output=& $git @args 2>&1 | ForEach-Object { "$_" }; return @{code=$LASTEXITCODE;output=$output} }
function Run { $ErrorActionPreference='Continue'; $output=& $git @args 2>&1 | ForEach-Object { "$_" }; if($LASTEXITCODE){throw ('git '+($args -join ' ')+"`n"+($output -join "`n"))} }
function Edit([string]$path,[scriptblock]$change){
    $scene=Get-Content -LiteralPath $path -Raw -Encoding UTF8 | ConvertFrom-Json
    & $change $scene
    # .NET resolves relative paths against the process folder, not the PowerShell location.
    $full=Join-Path (Get-Location).Path $path
    [IO.File]::WriteAllText($full,($scene | ConvertTo-Json -Depth 64),(New-Object Text.UTF8Encoding($false)))
}

$stage=Join-Path $env:TEMP ('CG2TeamWorkflow-'+[Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $stage | Out-Null
Push-Location $stage
try {
    Run init -q
    Run config user.name 'Test'
    Run config user.email 'test@example.invalid'
    Run config core.autocrlf false
    $driver='powershell -NoProfile -ExecutionPolicy Bypass -File "'+(Join-Path $projectRoot 'Tools/Team/MergeDocument.ps1').Replace('\','/')+'" %O %A %B'
    Run config merge.cg2document.name 'CG2 document merge'
    Run config merge.cg2document.driver $driver
    Set-Content -LiteralPath '.gitattributes' -Value '*.json merge=cg2document' -Encoding ASCII
    Copy-Item -LiteralPath (Join-Path $projectRoot 'Resources/Scenes/NewScene.json') -Destination 'Scene.json'
    Run add .
    Run commit -q -m base
    Run branch base-point

    # Different objects: both changes survive.
    Run checkout -q -b theirs
    Edit 'Scene.json' { param($s) $s.gameObjects[0].name='Their Camera' }
    Run commit -q -am theirs
    Run checkout -q -b ours base-point
    Edit 'Scene.json' { param($s) $s.gameObjects[1].name='Our Sun' }
    Run commit -q -am ours
    Check ((Git merge --no-edit -q theirs).code -eq 0) 'edits to different objects merge without a conflict'
    $merged=Get-Content -LiteralPath 'Scene.json' -Raw -Encoding UTF8 | ConvertFrom-Json
    Check ($merged.gameObjects[0].name -eq 'Their Camera') 'their edit is in the result'
    Check ($merged.gameObjects[1].name -eq 'Our Sun') 'our edit is in the result'

    # The same field: an ordinary Git conflict, with markers the project validation rejects.
    Run checkout -q -b conflict-theirs base-point
    Edit 'Scene.json' { param($s) $s.gameObjects[0].name='Theirs' }
    Run commit -q -am conflict-theirs
    Run checkout -q -b conflict-ours base-point
    Edit 'Scene.json' { param($s) $s.gameObjects[0].name='Ours' }
    Run commit -q -am conflict-ours
    Check ((Git merge --no-edit -q conflict-theirs).code -ne 0) 'the same field changed twice stops the merge'
    $text=Get-Content -LiteralPath 'Scene.json' -Raw -Encoding UTF8
    Check ($text.Contains('<<<<<<<')) 'a conflict leaves the usual markers'
    Run merge --abort
} finally {
    Pop-Location
    Remove-Item -LiteralPath $stage -Recurse -Force -ErrorAction SilentlyContinue
}

$printed=& (Join-Path $PSScriptRoot 'CreateTeamRepository.ps1') -Url 'https://example.invalid/team.git' -PrintOnly
Check ($printed.Count -eq 3) 'the repository script lists its three steps'
Check (($printed -join "`n").Contains('push -u origin --all')) 'the repository script pushes every branch'
Check ((& $git -C $projectRoot remote get-url origin) -notlike '*example.invalid*') 'printing changes nothing'

& (Join-Path $PSScriptRoot 'CheckScenes.ps1')
if($failures){throw ($failures.ToString()+' checks failed.')}
Write-Output 'Team workflow tests passed.'
