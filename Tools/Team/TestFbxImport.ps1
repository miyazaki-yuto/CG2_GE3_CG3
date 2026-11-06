
$ErrorActionPreference='Stop'
$projectRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$settings=Get-Content -LiteralPath (Join-Path $PSScriptRoot 'Toolchain.json') -Raw | ConvertFrom-Json
$vswhere=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vsPath=(& $vswhere -latest -products '*' -version $settings.visualStudioRange -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1)
if(!$vsPath){throw 'Visual Studio 18 / v145 is required.'}
$vcvars=Join-Path $vsPath 'VC/Auxiliary/Build/vcvars64.bat'
$environment=& cmd.exe /d /c ('"'+$vcvars+'" >nul && set')
foreach($line in $environment){if($line -match '^([^=]+)=(.*)$'){[Environment]::SetEnvironmentVariable($matches[1],$matches[2],'Process')}}
Push-Location $projectRoot
try {
    $outputDirectory=Join-Path $projectRoot '.local/Tests'
    New-Item -ItemType Directory -Path $outputDirectory -Force | Out-Null
    $includeDirectories=@($projectRoot)
    foreach($directory in @('App','Core','Components','Editor','Graphics','Math','Scene','Scripting')){$includeDirectories+=Join-Path $projectRoot ('Source/'+$directory)}
    $includeDirectories+=Join-Path $projectRoot 'externals/assimp/include'
    $includeDirectories+=Join-Path $projectRoot 'externals/assimp/build-v145/include'
    $includes=$includeDirectories | ForEach-Object { '/I'+$_ }
    $testName='FbxImportTests'
    $testObject=Join-Path $outputDirectory ($testName+'.obj')
    $testExe=Join-Path $outputDirectory ($testName+'.exe')
    & cl.exe /nologo /c /std:c++20 /utf-8 /EHsc /Zi /W4 /WX /MTd /D_DEBUG /DUSE_IMGUI /DUNICODE /D_UNICODE @includes (Join-Path $projectRoot ('Tests/'+$testName+'.cpp')) ('/Fo:'+ $testObject) ('/Fd:'+ (Join-Path $outputDirectory ($testName+'.compile.pdb')))
    if($LASTEXITCODE){throw 'FBX import test compilation failed.'}
    $objectDirectory=Join-Path $projectRoot 'Build/obj/x64/Debug'
    if(!(Test-Path -LiteralPath (Join-Path $objectDirectory 'EditorTeam.obj'))){throw 'Build Debug first: ./Tools/Team/Build.ps1 -Configuration Debug -SkipValidation'}
    $objects=@(Get-ChildItem -LiteralPath $objectDirectory -Filter '*.obj' | Where-Object Name -ne 'main.obj' | ForEach-Object FullName)
    $libraries=@((Join-Path $projectRoot 'externals/assimp/build-v145/lib/Debug/assimp-vc145-mtd.lib'),(Join-Path $projectRoot 'externals/assimp/build-v145/contrib/zlib/Debug/zlibstaticd.lib'),(Join-Path $projectRoot 'externals/DirectXTex/Bin/Desktop_2022_Win10/x64/Debug/DirectXTex.lib'),'xaudio2.lib','user32.lib','gdi32.lib','shell32.lib','ole32.lib','uuid.lib','advapi32.lib')
    & link.exe /nologo ('/OUT:'+ $testExe) /DEBUG /SUBSYSTEM:CONSOLE $testObject @objects @libraries
    if($LASTEXITCODE){throw 'FBX import test link failed.'}
    $env:PATH=$projectRoot+';'+$env:PATH
    $stage=Join-Path $outputDirectory ('FbxImport-'+[Guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Force -Path (Join-Path $stage 'Resources') | Out-Null
    Copy-Item -Path (Join-Path $projectRoot 'Tests/Fixtures/Fbx/*.fbx') -Destination (Join-Path $stage 'Resources')
    Copy-Item -LiteralPath (Join-Path $projectRoot 'externals/assimp/test/models/FBX/animation_with_skeleton.fbx') -Destination (Join-Path $stage 'Resources/Binary.fbx')
    Copy-Item -LiteralPath (Join-Path $projectRoot 'externals/assimp/test/models/FBX/embedded_ascii/box_embedded_texture_fragmented.fbx') -Destination (Join-Path $stage 'Resources/Embedded.fbx')
    New-Item -ItemType Directory -Force -Path (Join-Path $stage 'Input/Textures') | Out-Null
    Copy-Item -LiteralPath (Join-Path $projectRoot 'Tests/Fixtures/Fbx/Textured.fbx') -Destination (Join-Path $stage 'Input/Textured.fbx')
    Copy-Item -LiteralPath (Join-Path $projectRoot 'Resources/White.png') -Destination (Join-Path $stage 'Input/Textures/Body.png')
    Copy-Item -LiteralPath (Join-Path $projectRoot 'externals/assimp/test/models/glTF2/simple_skin') -Destination (Join-Path $stage 'Resources/LegacyGLTF') -Recurse
    Push-Location $stage
    try { & $testExe; $result=$LASTEXITCODE } finally { Pop-Location }
    if($result){throw 'FBX import regression failed.'}
    if($LASTEXITCODE){throw 'FBX import regression tests failed.'}
} finally {Pop-Location}
