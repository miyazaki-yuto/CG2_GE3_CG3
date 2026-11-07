param(
    [string]$OutputPath,
    # Skip compiling the engine and use the Release build that already exists.
    [switch]$SkipBuild,
    # Leave Resources and Shaders as plain folders instead of Game.pak.
    [switch]$NoPackage,
    # Ship without dxcompiler.dll. A shader the cache missed, such as an effect started only from
    # a script, then fails instead of compiling, so test the whole game before using this.
    [switch]$NoShaderCompiler
)
$ErrorActionPreference='Stop'
$projectRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$executable=Join-Path $projectRoot 'Build/bin/x64/Release/CG2.exe'
if(!$SkipBuild){
    & (Join-Path $PSScriptRoot 'Build.ps1') -Configuration Release
    if($LASTEXITCODE){throw 'The Release build failed.'}
}
if(!(Test-Path -LiteralPath $executable)){throw 'No Release build was found. Run this without -SkipBuild.'}

# The game's name decides the output folder and the executable's name.
$gameName='Game'
$projectFile=Join-Path $projectRoot 'Resources/GameProject.json'
if(Test-Path -LiteralPath $projectFile){
    $project=Get-Content -LiteralPath $projectFile -Raw -Encoding UTF8 | ConvertFrom-Json
    if($project.game -and $project.game.name){$gameName=$project.game.name}
}
if(!$OutputPath){$OutputPath=Join-Path $projectRoot ('Artifacts/Game-'+$gameName+'-'+(Get-Date -Format 'yyyyMMdd-HHmmss'))}
if(Test-Path -LiteralPath $OutputPath){throw ('The output folder already exists: '+$OutputPath)}
New-Item -ItemType Directory -Path $OutputPath | Out-Null
$OutputPath=(Resolve-Path -LiteralPath $OutputPath).Path
Write-Output ('Output: '+$OutputPath)

# Development-only folders stay out unless a game asset really refers to something inside them.
$resources=Join-Path $projectRoot 'Resources'
$excludedFolders=@('Samples','Templates','Starters')
function Get-RelativePath([string]$path){return $path.Substring($resources.Length+1)}
function Test-Excluded([string]$relative){return ($excludedFolders -contains ($relative -split '[\\/]')[0])}
$allFiles=Get-ChildItem -LiteralPath $resources -Recurse -File | Where-Object {
    $_.FullName -notmatch '[\\/]\.local[\\/]' -and $_.Extension -ne '.md'
}
$guidToFile=@{}
foreach($meta in ($allFiles | Where-Object Extension -eq '.meta')){
    $match=[regex]::Match((Get-Content -LiteralPath $meta.FullName -Raw -Encoding UTF8),'"guid"\s*:\s*"([0-9a-fA-F-]{36})"')
    if($match.Success){$guidToFile[$match.Groups[1].Value.ToLowerInvariant()]=$meta.FullName.Substring(0,$meta.FullName.Length-5)}
}
$textExtensions=@('.json','.prefab','.vscript','.material','.poststack','.mtl')
$included=New-Object 'System.Collections.Generic.HashSet[string]'
$pending=New-Object 'System.Collections.Generic.Queue[string]'
foreach($file in $allFiles){
    if(!(Test-Excluded (Get-RelativePath $file.FullName))){
        [void]$included.Add($file.FullName)
        if($textExtensions -contains $file.Extension){$pending.Enqueue($file.FullName)}
    }
}
# A referenced asset brings its whole folder, because a model finds its textures by relative path.
while($pending.Count -gt 0){
    $text=Get-Content -LiteralPath $pending.Dequeue() -Raw -Encoding UTF8
    if(!$text){continue}
    foreach($match in [regex]::Matches($text,'[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}')){
        $target=$guidToFile[$match.Value.ToLowerInvariant()]
        if(!$target -or $included.Contains($target)){continue}
        foreach($file in ($allFiles | Where-Object DirectoryName -eq (Split-Path -LiteralPath $target))){
            if($included.Add($file.FullName) -and ($textExtensions -contains $file.Extension)){$pending.Enqueue($file.FullName)}
        }
    }
}
foreach($path in $included){
    $target=Join-Path $OutputPath ('Resources/'+(Get-RelativePath $path))
    New-Item -ItemType Directory -Force -Path (Split-Path -LiteralPath $target) | Out-Null
    Copy-Item -LiteralPath $path -Destination $target
}
Write-Output ('Resources: '+$included.Count+' of '+@($allFiles).Count+' files')
Copy-Item -LiteralPath (Join-Path $projectRoot 'Shaders') -Destination $OutputPath -Recurse

$gameExecutable=Join-Path $OutputPath ($gameName+'.exe')
Copy-Item -LiteralPath $executable -Destination $gameExecutable
Get-ChildItem -LiteralPath (Split-Path -LiteralPath $executable) -Filter '*.dll' | Copy-Item -Destination $OutputPath
foreach($runtime in @('dxcompiler.dll','dxil.dll')){Copy-Item -LiteralPath (Join-Path $projectRoot $runtime) -Destination $OutputPath -Force}

function Invoke-Game([string[]]$arguments,[string]$step){
    $process=Start-Process -FilePath $gameExecutable -ArgumentList $arguments -WorkingDirectory $OutputPath -WindowStyle Hidden -PassThru
    if(!$process.WaitForExit(300000)){
        $process.Kill()
        throw ($step+' did not finish in 5 minutes.')
    }
    if($process.ExitCode){throw ($step+' failed with exit code '+$process.ExitCode+'.')}
}
Invoke-Game @('--build-shader-cache') 'Building the shader cache'
$cacheCount=@(Get-ChildItem -LiteralPath (Join-Path $OutputPath 'Shaders/Cache') -File).Count
Write-Output ('Shader cache: '+$cacheCount+' shaders')
if($NoShaderCompiler){
    foreach($runtime in @('dxcompiler.dll','dxil.dll')){Remove-Item -LiteralPath (Join-Path $OutputPath $runtime)}
}
Invoke-Game @('--smoke-test','120') 'The game'

if(!$NoPackage){
    Invoke-Game @('--pack-resources',('"'+$OutputPath+'"'),('"'+(Join-Path $OutputPath 'Game.pak')+'"')) 'Packing'
    foreach($folder in @('Resources','Shaders')){Remove-Item -LiteralPath (Join-Path $OutputPath $folder) -Recurse -Force}
    # The data folder is per user, so remove what this check unpacked.
    $cache=Join-Path $env:LOCALAPPDATA ('CG2Games/'+$gameName)
    if(Test-Path -LiteralPath $cache){Remove-Item -LiteralPath $cache -Recurse -Force}
    Invoke-Game @('--smoke-test','120') 'The packaged game'
    if(Test-Path -LiteralPath $cache){Remove-Item -LiteralPath $cache -Recurse -Force}
}
foreach($folder in @('logs','.local')){
    $leftover=Join-Path $OutputPath $folder
    if(Test-Path -LiteralPath $leftover){Remove-Item -LiteralPath $leftover -Recurse -Force}
}
$revision=(& git -C $projectRoot rev-parse HEAD 2>$null | Select-Object -First 1)
@{game=$gameName;engineRevision=$revision;builtAtUtc=[DateTime]::UtcNow.ToString('o')} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $OutputPath 'GameBuild.json') -Encoding UTF8
$size=(Get-ChildItem -LiteralPath $OutputPath -Recurse -File | Measure-Object Length -Sum).Sum
Write-Output ('Finished: '+$OutputPath+' ('+[math]::Round($size/1MB)+' MB)')
