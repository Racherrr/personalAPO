#Requires -Version 5.1
[CmdletBinding(SupportsShouldProcess, ConfirmImpact='High')]
param(
    [Parameter(Mandatory)][string]$PackageDirectory,
    [Parameter(Mandatory)][ValidatePattern('^[0-9A-Fa-f]{64}$')][string]$ManifestSha256,
    [switch]$RecoveryHelperOnly
)

$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\DevApoLifecycle.ps1"
$PackageDirectory = (Resolve-Path -LiteralPath $PackageDirectory).Path
$name = if ($RecoveryHelperOnly) { 'PersonalApoRecovery.exe' } else { 'DeviceSelector.exe' }
$format = if ($RecoveryHelperOnly) { 3 } else { 2 }
$manifest = Read-DevManifest $PackageDirectory $ManifestSha256 @($name) $format
$expected = $manifest.files.PSObject.Properties[$name].Value
$payload = Join-Path $PackageDirectory $name
if ((Get-FileHash -LiteralPath $payload -Algorithm SHA256).Hash -ne $expected) {
    throw 'The package executable does not match the approved manifest.'
}
$target = Join-Path $Bin $name
if (!$PSCmdlet.ShouldProcess($target, 'Install the protected executable from the approved package')) { return }

Assert-DevAdministrator
$lock = Lock-DevLifecycle
try {
    $installed = Get-ItemProperty -LiteralPath $DevKey
    if ($installed.PersonalApoDev -ne 1 -or $installed.InstallPath -ne $Bin -or
        $installed.ConfigPath -ne $Config -or !(Test-DevRegistration)) {
        throw 'The owned development APO installation could not be verified.'
    }
    Assert-DevRoot
    Assert-DevTree $Bin
    $previousHash = $null
    if (Test-Path -LiteralPath $target) {
        Assert-DevProtected $target
        $previousHash = (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash
    } elseif (!$RecoveryHelperOnly) { throw 'The installed Device Selector is missing.' }
    if ($previousHash -eq $expected) {
        Write-Output 'The approved executable is already installed.'
        return
    }

    $id = [guid]::NewGuid().ToString('N')
    $stage = Join-Path $Bin "selector-$id.new"
    $backup = Join-Path $Bin "selector-$id.bak"
    $rejected = Join-Path $Bin "selector-$id.rejected"
    try {
        Copy-Item -LiteralPath (Join-Path $PackageDirectory $name) -Destination $stage
        Set-DevOwner $stage
        Assert-DevProtected $stage
        Assert-DevAmd64 $stage
        if ((Get-FileHash -LiteralPath $stage -Algorithm SHA256).Hash -ne $expected) {
            throw 'The staged executable does not match the approved hash.'
        }
        if ($previousHash) { [IO.File]::Replace($stage, $target, $backup) }
        else { [IO.File]::Move($stage, $target) }
        Assert-DevProtected $target
        if ((Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -ne $expected) {
            throw 'The installed executable could not be verified.'
        }
    } catch {
        $failure = $_
        try {
            if (Test-Path -LiteralPath $backup -PathType Leaf) {
                Assert-DevProtected $backup
                if ((Get-FileHash -LiteralPath $backup -Algorithm SHA256).Hash -ne $previousHash) {
                    throw 'The previous executable backup hash does not match.'
                }
                if (Test-Path -LiteralPath $target) { [IO.File]::Replace($backup, $target, $rejected) }
                else { [IO.File]::Move($backup, $target) }
            }
            if (!$previousHash) {
                if (Test-Path -LiteralPath $target) {
                    Assert-DevProtected $target
                    Remove-Item -LiteralPath $target -Force
                }
            } else {
                Assert-DevProtected $target
                if ((Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -ne $previousHash) {
                    throw 'The previous executable hash could not be verified.'
                }
            }
            if (Test-Path -LiteralPath $rejected) { Remove-Item -LiteralPath $rejected -Force }
        } catch {
            throw "Update failed: $failure. Restoration could not be verified: $_. Check $target and $backup."
        }
        throw $failure
    } finally {
        if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Force }
    }
    if ($previousHash) { Remove-Item -LiteralPath $backup -Force }
    Write-Output "Installed the protected executable: $target"
} finally {
    $lock.ReleaseMutex()
    $lock.Dispose()
}
