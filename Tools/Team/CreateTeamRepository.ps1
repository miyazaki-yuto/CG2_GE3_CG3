param(
    [Parameter(Mandatory=$true)][string]$Url,
    # Shows what would run without changing anything.
    [switch]$PrintOnly
)
# Publishes this clone as the team's repository. Run it once, in a new clone of the engine.
# Make the empty repository on the server first. LFS files are fetched before the remote changes,
# because a plain push only sends what this clone already has.
$ErrorActionPreference='Stop'
Push-Location ([IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..')))
try {
    if(!(Get-Command git -ErrorAction SilentlyContinue)){throw 'Git is missing. Run: winget install Git.Git'}
    $steps=@(
        @('lfs','fetch','--all','origin'),
        @('remote','rename','origin','upstream'),
        @('remote','add','origin',$Url),
        @('push','-u','origin','--all'),
        @('lfs','push','--all','origin')
    )
    if($PrintOnly){
        foreach($step in $steps){Write-Output ('git '+($step -join ' '))}
        return
    }
    $status=& git status --porcelain --ignore-submodules=dirty
    if($status){throw 'Commit or discard your changes first, so nothing is left behind.'}
    $remotes=& git remote
    if($remotes -contains 'upstream'){throw 'This clone already has an upstream remote. It may have been converted already.'}
    if($remotes -notcontains 'origin'){throw 'This clone has no origin remote to fetch from.'}
    foreach($step in $steps){
        Write-Output ('git '+($step -join ' '))
        & git @step
        if($LASTEXITCODE){throw ('Failed: git '+($step -join ' '))}
    }
    Write-Output 'Done. Everyone can now clone the new URL and run Tools/Team/Setup.ps1.'
    Write-Output 'On the server, require the "Team build and validation" check before merging to the main branch.'
} finally {Pop-Location}
