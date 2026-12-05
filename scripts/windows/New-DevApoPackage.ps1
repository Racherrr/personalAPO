#Requires -Version 5.1
[CmdletBinding()]
param([Parameter(Mandatory)][string]$PackageDirectory, [switch]$IncludeApplication, [switch]$DeviceSelectorOnly, [switch]$RecoveryHelperOnly)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\DevApoLifecycle.ps1"
if ($DeviceSelectorOnly -and $RecoveryHelperOnly) { throw 'Choose one protected component.' }
if (($DeviceSelectorOnly -or $RecoveryHelperOnly) -and $IncludeApplication) { throw 'Choose a full package to include the application.' }
$repo = Split-Path (Split-Path $PSScriptRoot)
if (Test-Path -LiteralPath $PackageDirectory) { throw 'Choose a new package directory.' }
$output = New-Item -ItemType Directory -Path $PackageDirectory
$files = [ordered]@{}
$payload = if ($RecoveryHelperOnly) { @('PersonalApoRecovery.exe') } elseif ($DeviceSelectorOnly) { @('DeviceSelector.exe') } else { $Binaries + $Runtime }
foreach ($name in $payload) {
    $source = if ($Binaries -contains $name -or $RecoveryHelperOnly) { Join-Path $repo "x64/Release/$name" }
        else { Join-Path $repo "Setup/lib64/$name" }
    $target = Join-Path $output.FullName $name
    $null = New-Item -ItemType Directory -Force -Path (Split-Path $target)
    Copy-Item -LiteralPath $source -Destination $target
    $files[$name] = (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash
}
if ($IncludeApplication) {
    $app = Join-Path $repo 'x64/Release/personalAPO-app'
    foreach ($file in 'personalAPO.exe','PersonalApoUI.exe','Qt6Core.dll','platforms/qwindows.dll') {
        if (!(Test-Path -LiteralPath (Join-Path $app $file) -PathType Leaf)) {
            throw 'Build the combined application with Build-OriginalX64.ps1 -Target UI first.'
        }
    }
    # The unelevated app is separate from the approved APO payload and manifest.
    Copy-Item -LiteralPath $app -Destination (Join-Path $output.FullName 'application') -Recurse
}
$manifest = Join-Path $output.FullName 'manifest.json'
$format = if ($RecoveryHelperOnly) { 3 } elseif ($DeviceSelectorOnly) { 2 } else { 1 }
[ordered]@{ format = $format; files = $files } | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $manifest -Encoding UTF8
Get-FileHash -LiteralPath $manifest -Algorithm SHA256
