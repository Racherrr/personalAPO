#Requires -Version 5.1
[CmdletBinding()]
param([switch]$UseExistingBuild, [switch]$SmokeTest, [string]$Compiler)
$ErrorActionPreference = 'Stop'
$repo = Split-Path (Split-Path $PSScriptRoot)
if (!$Compiler) { $Compiler = Join-Path $repo 'build-windows-deps\inno-6.7.3\ISCC.exe' }
if (!(Test-Path -LiteralPath $Compiler -PathType Leaf)) { throw 'Specify -Compiler with the path to Inno Setup 6.7.3 ISCC.exe.' }
if (!$UseExistingBuild) {
    foreach ($target in 'Original','RecoveryHelper','UI') { & "$PSScriptRoot\Build-OriginalX64.ps1" -Target $target }
}
. "$PSScriptRoot\DevApoLifecycle.ps1"
$release = Join-Path $repo 'x64\Release'
$out = Join-Path $repo 'build-personal-setup'
$null = New-Item -ItemType Directory -Path $out -Force
if ((Get-Item -LiteralPath $out).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Invalid output directory.' }
$token = [guid]::NewGuid().ToString('N')
$stage = Join-Path $out "stage-$token"
$engine = Join-Path $stage 'engine'
$app = Join-Path $stage 'application'
$null = New-Item -ItemType Directory -Path $app
try {
    $hash = (& "$PSScriptRoot\New-DevApoPackage.ps1" -PackageDirectory $engine).Hash
    $helper = Join-Path $engine 'PersonalApoRecovery.exe'
    Copy-Item -LiteralPath "$release\PersonalApoRecovery.exe" -Destination $helper
    $helperHash = (Get-FileHash -LiteralPath $helper).Hash
    $files = @('personalAPO.exe','PersonalApoUI.exe','Qt6Core.dll','Qt6Gui.dll','Qt6Network.dll','Qt6Widgets.dll',
        'd3dcompiler_47.dll','dxcompiler.dll','dxil.dll','generic\qtuiotouchplugin.dll','imageformats\qgif.dll',
        'imageformats\qico.dll','imageformats\qjpeg.dll','networkinformation\qnetworklistmanager.dll',
        'platforms\qwindows.dll','styles\qmodernwindowsstyle.dll','tls\qcertonlybackend.dll',
        'tls\qopensslbackend.dll','tls\qschannelbackend.dll')
    foreach ($file in $files) {
        $dest = Join-Path $app $file
        $null = New-Item -ItemType Directory -Force -Path (Split-Path $dest)
        Copy-Item -LiteralPath "$release\personalAPO-app\$file" -Destination $dest
    }
    Copy-Item -LiteralPath "$release\PersonalApoShortcut.exe" -Destination $app
    Copy-Item -LiteralPath "$PSScriptRoot\GameShortcut.ps1" -Destination $app
    foreach ($dll in $Runtime -match '^(msvcp|vcruntime)') {
        Copy-Item -LiteralPath "$engine\$dll" -Destination $app
    }
    foreach ($file in Get-ChildItem $stage -Recurse -File | Where-Object Extension -in '.exe','.dll') {
        Assert-DevAmd64 $file.FullName
    }
    $params = @('/Q',"/DStage=$stage","/DManifestHash=$hash","/DHelperHash=$helperHash")
    $source = Join-Path $repo 'Setup\personalAPO.iss'
    if ($SmokeTest) {
        $test = Join-Path $out "smoke-$token"
        $null = New-Item -ItemType Directory -Path $test
        & $Compiler @params "/DSmokeRoot=$test" "/DQuickTest" "/O$test" $source
        if ($LASTEXITCODE) { throw 'Smoke compilation failed.' }
        & "$PSScriptRoot\Test-PersonalSetup.ps1" -TestDirectory $test -Stage $stage
    }
    & $Compiler @params $source
    if ($LASTEXITCODE) { throw 'Setup compilation failed.' }
    Get-FileHash -LiteralPath "$out\personalAPO-Setup-1.0.0-rc2-x64.exe"
} finally {
    if ($stage -eq (Join-Path $repo "build-personal-setup\stage-$token") -and
        (Get-Item -LiteralPath $stage).FullName -eq $stage -and
        !((Get-Item -LiteralPath $out).Attributes -band [IO.FileAttributes]::ReparsePoint) -and
        !((Get-Item -LiteralPath $stage).Attributes -band [IO.FileAttributes]::ReparsePoint) -and
        !(Get-ChildItem -LiteralPath $stage -Force -Recurse -Attributes ReparsePoint)) {
        Remove-Item -LiteralPath $stage -Recurse -Force
    }
}
