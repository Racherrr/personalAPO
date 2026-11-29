#Requires -Version 5.1
[CmdletBinding(SupportsShouldProcess, ConfirmImpact='High')]
param(
    [Parameter(Mandatory)][string]$PackageDirectory,
    [Parameter(Mandatory)][ValidatePattern('^[0-9A-Fa-f]{64}$')][string]$ManifestSha256
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\DevApoLifecycle.ps1"
$package = (Resolve-Path -LiteralPath $PackageDirectory).Path
$manifest = Read-DevManifest $package $ManifestSha256
$binary = Join-Path $Bin 'DeviceSelector.exe'
if (!$PSCmdlet.ShouldProcess($binary, 'Replace approved Device Selector; keep APO registration and settings')) { return }
Assert-DevAdministrator
$lock = Lock-DevLifecycle
try {
    Assert-DevRoot
    Assert-DevProtected $Bin
    $installed = Get-ItemProperty -LiteralPath $DevKey
    if ($installed.PersonalApoDev -ne 1 -or $installed.InstallPath -ne $Bin -or $installed.ConfigPath -ne $Config -or !(Test-DevRegistration)) {
        throw 'A registered development APO installation is required.'
    }
    foreach ($name in $Binaries + $Runtime) {
        $existing = Join-Path $Bin $name
        Assert-DevProtected $existing
        if ($name -ne 'DeviceSelector.exe' -and
            (Get-FileHash -LiteralPath $existing -Algorithm SHA256).Hash -ne $manifest.files.PSObject.Properties[$name].Value) {
            throw "The installed payload differs from the approved package: $name. Use the matching original build outputs."
        }
    }
    $candidate = Join-Path $Bin ("selector-" + [guid]::NewGuid().ToString('N') + ".tmp")
    $backup = "$candidate.bak"
    try {
        Copy-Item -LiteralPath (Join-Path $package 'DeviceSelector.exe') -Destination $candidate
        Set-DevOwner $candidate
        Assert-DevProtected $candidate
        Assert-DevAmd64 $candidate
        if ((Get-FileHash -LiteralPath $candidate -Algorithm SHA256).Hash -ne $manifest.files.'DeviceSelector.exe') {
            throw 'Device Selector hash does not match the approved package.'
        }
        if ((Get-FileHash -LiteralPath $binary -Algorithm SHA256).Hash -ne $manifest.files.'DeviceSelector.exe') {
            [IO.File]::Replace($candidate, $binary, $backup)
        }
        try {
            Assert-DevProtected $binary
            Set-ItemProperty -LiteralPath $DevKey -Name PersonalApoManifest -Value $ManifestSha256
        } catch {
            if (Test-Path -LiteralPath $backup) { [IO.File]::Replace($backup, $binary, [NullString]::Value) }
            throw
        }
        if (Test-Path -LiteralPath $backup) { Remove-Item -LiteralPath $backup }
    } finally {
        if (Test-Path -LiteralPath $candidate) { Remove-Item -LiteralPath $candidate }
    }
    Write-Output 'Device Selector updated. APO registration and configuration were kept.'
} finally {
    $lock.ReleaseMutex()
    $lock.Dispose()
}
