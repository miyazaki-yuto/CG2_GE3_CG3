param([ValidateSet('Development','Release','Debug')][string]$Configuration='Development',[switch]$SkipValidation,[switch]$Package)
$ErrorActionPreference='Stop'
$projectRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$settings=Get-Content -LiteralPath (Join-Path $PSScriptRoot 'Toolchain.json') -Raw | ConvertFrom-Json
& (Join-Path $PSScriptRoot 'Setup.ps1') -CheckOnly
if($LASTEXITCODE){exit $LASTEXITCODE}
$vswhere=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vsPath=(& $vswhere -latest -products '*' -version $settings.visualStudioRange -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1)
$msbuild=Join-Path $vsPath 'MSBuild/Current/Bin/amd64/MSBuild.exe'
Push-Location $projectRoot
try {
    & $msbuild (Join-Path $projectRoot 'CG2.slnx') /t:Build ('/p:Configuration='+$Configuration) /p:Platform=x64 ('/p:WindowsTargetPlatformVersion='+$settings.windowsSdk) /m:1 /nr:false /nologo /v:minimal
    if($LASTEXITCODE){throw 'Engine build failed.'}
    $executable=Join-Path $projectRoot ('Build/bin/x64/'+$Configuration+'/CG2.exe')
    if(!$SkipValidation) {
        $reportDirectory=Join-Path $projectRoot '.local/Validation'
        New-Item -ItemType Directory -Force -Path $reportDirectory | Out-Null
        $reportPath=Join-Path $reportDirectory 'ProjectReport.json'
        $check=Start-Process -FilePath $executable -ArgumentList @('--validate-project',('"'+$projectRoot+'"'),'--report',('"'+$reportPath+'"')) -WorkingDirectory $projectRoot -WindowStyle Hidden -Wait -PassThru
        if(Test-Path -LiteralPath $reportPath){Get-Content -LiteralPath $reportPath}
        if($check.ExitCode){throw ('Project validation failed. See '+$reportPath)}
    }
    if($Package) {
        # Unique destinations prevent overwriting another developer's package.
        $packageDirectory=Join-Path $projectRoot ('Artifacts/Editor-'+$Configuration+'-'+[Guid]::NewGuid().ToString('N'))
        New-Item -ItemType Directory -Path $packageDirectory -Force | Out-Null
        Copy-Item -LiteralPath $executable -Destination $packageDirectory
        foreach($item in @('Resources','Shaders','Tools/Team/README.md')) {
            $source=Join-Path $projectRoot $item
            if(Test-Path -LiteralPath $source){Copy-Item -LiteralPath $source -Destination $packageDirectory -Recurse}
        }
        Get-ChildItem -LiteralPath (Split-Path $executable) -Filter '*.dll' | Copy-Item -Destination $packageDirectory
        foreach($runtime in @('dxcompiler.dll','dxil.dll')) {
            $source=Join-Path $projectRoot $runtime
            if(Test-Path -LiteralPath $source){Copy-Item -LiteralPath $source -Destination $packageDirectory}
        }
        $revision=(& git -C $projectRoot rev-parse HEAD 2>$null | Select-Object -First 1)
        @{configuration=$Configuration;engineRevision=$revision;toolchain=$settings;builtAtUtc=[DateTime]::UtcNow.ToString('o')} | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $packageDirectory 'EditorBuild.json') -Encoding UTF8
        Write-Output ('Editor package: '+$packageDirectory)
    }
} finally {Pop-Location}

