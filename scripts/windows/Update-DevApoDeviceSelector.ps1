#Requires -Version 5.1
[CmdletBinding(SupportsShouldProcess, ConfirmImpact='High')]
param(
    [Parameter(Mandatory)][string]$PackageDirectory,
    [Parameter(Mandatory)][ValidatePattern('^[0-9A-Fa-f]{64}$')][string]$ManifestSha256
)

$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\DevApoLifecycle.ps1"
$PackageDirectory = (Resolve-Path -LiteralPath $PackageDirectory).Path
$name = 'DeviceSelector.exe'
$manifest = Read-DevManifest $PackageDirectory $ManifestSha256 @($name) 2
$expected = $manifest.files.PSObject.Properties[$name].Value
$target = Join-Path $Bin $name
if (!$PSCmdlet.ShouldProcess($target, 'Replace the protected Device Selector from the approved package')) { return }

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
    Assert-DevProtected $target
    $previousHash = (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash
    if ($previousHash -eq $expected) {
        Write-Output 'The approved Device Selector is already installed.'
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
            throw 'The staged Device Selector does not match the approved hash.'
        }
        [IO.File]::Replace($stage, $target, $backup)
        Assert-DevProtected $target
        if ((Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -ne $expected) {
            throw 'The installed Device Selector could not be verified.'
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
            Assert-DevProtected $target
            if ((Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -ne $previousHash) {
                throw 'The previous executable hash could not be verified.'
            }
            if (Test-Path -LiteralPath $rejected) { Remove-Item -LiteralPath $rejected -Force }
        } catch {
            throw "Update failed: $failure. Restoration could not be verified: $_. Check $target and $backup."
        }
        throw $failure
    } finally {
        if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Force }
    }
    Remove-Item -LiteralPath $backup -Force
    Write-Output "Updated the protected Device Selector: $target"
} finally {
    $lock.ReleaseMutex()
    $lock.Dispose()
}
