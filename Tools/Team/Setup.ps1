param([switch]$CheckOnly,[switch]$SkipSubmodules,[switch]$SkipLfs)
$ErrorActionPreference='Stop'
$projectRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$settings=Get-Content -LiteralPath (Join-Path $PSScriptRoot 'Toolchain.json') -Raw | ConvertFrom-Json
$vswhere=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
if (!(Test-Path -LiteralPath $vswhere)) {throw 'Install Visual Studio 2026 with Desktop development with C++.'}
$vsPath=(& $vswhere -latest -products '*' -version $settings.visualStudioRange -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1)
if (!$vsPath) {throw 'Visual Studio 18 / C++ v145 is required. See Tools/Team/README.md.'}
$sdkDirectory=Join-Path ${env:ProgramFiles(x86)} ('Windows Kits/10/Include/'+$settings.windowsSdk)
if (!(Test-Path -LiteralPath $sdkDirectory)) {throw ('Windows SDK '+$settings.windowsSdk+' is required.')}
$msbuild=Join-Path $vsPath 'MSBuild/Current/Bin/amd64/MSBuild.exe'
if (!(Test-Path -LiteralPath $msbuild)) {throw 'MSBuild is missing.'}
if (!(Get-Command cmake -ErrorAction SilentlyContinue)) {
    $bundled=Join-Path $vsPath 'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin'
    if (!(Test-Path -LiteralPath (Join-Path $bundled 'cmake.exe'))) {throw 'CMake is missing. Run: winget install Kitware.CMake'}
    $env:PATH=$bundled+';'+$env:PATH
}
# Visual Studio installs Git without adding it to PATH, so a missing command is not a missing tool.
if (!(Get-Command git -ErrorAction SilentlyContinue)) {
    $bundledGit=Join-Path $vsPath 'Common7/IDE/CommonExtensions/Microsoft/TeamFoundation/Team Explorer/Git/cmd'
    if (!(Test-Path -LiteralPath (Join-Path $bundledGit 'git.exe'))) {throw 'Git is missing. Run: winget install Git.Git'}
    $env:PATH=$bundledGit+';'+$env:PATH
}
# Called through cmd so a missing LFS only sets the exit code instead of raising a PowerShell error.
& cmd.exe /d /c 'git lfs version >nul 2>&1'
$hasLfs=$LASTEXITCODE -eq 0
if (!$hasLfs) {Write-Warning 'Git LFS is missing. FBX and audio files cannot be added or downloaded. Run: winget install GitHub.GitLFS'}
Write-Output ('Toolchain OK: '+$vsPath+' / '+$settings.toolset+' / SDK '+$settings.windowsSdk)
if ($CheckOnly) {return}
Push-Location $projectRoot
try {
    if (!$SkipSubmodules) { & git submodule update --init --recursive; if($LASTEXITCODE){throw 'Submodule initialization failed.'} }
    if (!$SkipLfs) {
        if(!$hasLfs){throw 'Git LFS is missing. Run: winget install GitHub.GitLFS'}
        & git lfs install --local; if($LASTEXITCODE){throw 'Git LFS initialization failed.'}
        & git lfs pull; if($LASTEXITCODE){throw 'Git LFS download failed.'}
    }
    # Lets Git combine scene edits by object. The setting is per clone, so everyone runs this.
    & git config merge.cg2document.name 'CG2 document merge'
    & git config merge.cg2document.driver 'powershell -NoProfile -ExecutionPolicy Bypass -File Tools/Team/MergeDocument.ps1 %O %A %B'
    if($LASTEXITCODE){throw 'Registering the merge driver failed.'}
    $source=Join-Path $projectRoot 'externals/assimp'
    if (!(Test-Path -LiteralPath (Join-Path $source 'CMakeLists.txt'))) {throw 'Assimp source is missing.'}
    $buildDirectory=Join-Path $projectRoot $settings.assimpBuild
    & cmake -S $source -B $buildDirectory -G $settings.generator -A x64 -T $settings.toolset ('-DCMAKE_SYSTEM_VERSION='+$settings.windowsSdk) ('-DCMAKE_MSVC_RUNTIME_LIBRARY='+$settings.msvcRuntime) -DBUILD_SHARED_LIBS=OFF -DASSIMP_BUILD_TESTS=OFF -DASSIMP_BUILD_ASSIMP_TOOLS=OFF -DASSIMP_BUILD_SAMPLES=OFF -DASSIMP_BUILD_ZLIB=ON -DASSIMP_BUILD_ALL_IMPORTERS_BY_DEFAULT=OFF -DASSIMP_BUILD_OBJ_IMPORTER=ON -DASSIMP_BUILD_GLTF_IMPORTER=ON -DASSIMP_BUILD_FBX_IMPORTER=ON
    if($LASTEXITCODE){throw 'Assimp configure failed.'}
    foreach($config in @('Debug','RelWithDebInfo','Release')) {
        & cmake --build $buildDirectory --config $config --parallel 4
        if($LASTEXITCODE){throw ('Assimp '+$config+' build failed.')}
    }
    Write-Output 'Setup complete. Open CG2.slnx in Visual Studio 2026, choose Development and press F5.'
} finally {Pop-Location}

