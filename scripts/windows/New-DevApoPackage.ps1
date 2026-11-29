#Requires -Version 5.1
[CmdletBinding()]
param([Parameter(Mandatory)][string]$PackageDirectory)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\DevApoLifecycle.ps1"
$repo = Split-Path (Split-Path $PSScriptRoot)
if (Test-Path -LiteralPath $PackageDirectory) { throw 'Choose a new package directory.' }
$output = New-Item -ItemType Directory -Path $PackageDirectory
$files = [ordered]@{}
foreach ($name in ($Binaries + $Runtime)) {
    $source = if ($Binaries -contains $name) { Join-Path $repo "x64/Release/$name" }
        else { Join-Path $repo "Setup/lib64/$name" }
    $target = Join-Path $output.FullName $name
    $null = New-Item -ItemType Directory -Force -Path (Split-Path $target)
    Copy-Item -LiteralPath $source -Destination $target
    $files[$name] = (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash
}
$manifest = Join-Path $output.FullName 'manifest.json'
[ordered]@{ format = 1; files = $files } | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $manifest -Encoding UTF8
Get-FileHash -LiteralPath $manifest -Algorithm SHA256
