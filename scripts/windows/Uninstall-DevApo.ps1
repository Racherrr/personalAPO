#Requires -Version 5.1
[CmdletBinding(SupportsShouldProcess, ConfirmImpact='High')]
param()
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\DevApoLifecycle.ps1"
if (!$PSCmdlet.ShouldProcess($Root, 'Unregister owned x64 APO and delete protected binaries; keep config')) { return }
Assert-DevAdministrator
$lock = Lock-DevLifecycle
try {
    if (!(Test-Path -LiteralPath $DevKey)) {
        if (Test-Path -LiteralPath $Bin) { throw 'Binaries remain without an ownership registry entry.' }
        Write-Output 'No personalAPO development installation found.'
        return
    }
    Assert-DevRoot
    $installed = Get-ItemProperty -LiteralPath $DevKey
    if ($installed.PersonalApoDev -ne 1 -or $installed.InstallPath -ne $Bin -or $installed.ConfigPath -ne $Config) {
        throw 'This is not an owned personalAPO development installation.'
    }
    if ($installed.SavedAudioFlagExists -notin 0,1 -or $null -eq $installed.SavedAudioFlagValue) {
        throw 'The previous audio protection flag cannot be restored safely.'
    }
    if (Test-Path -LiteralPath $Bin) { Assert-DevTree $Bin }
    if ((Test-Path -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Services\PersonalApoBootRecovery') -or
        (Test-Path -LiteralPath (Join-Path $Bin 'boot-r1.v1'))) {
        throw 'Disable Boot Recovery in personalAPO settings before uninstalling the protected binaries.'
    }
    Assert-NoDevSlots
    $registered = @(Get-DevRegistrationPaths | Where-Object { Test-Path -LiteralPath $_ })
    if ($registered.Count) {
        foreach ($name in ($Binaries + $Runtime)) { Assert-DevProtected (Join-Path $Bin $name) }
        if (!(Test-DevRegistration) -or $registered.Count -ne 4) { throw 'Unexpected or partial global registration. Nothing was removed.' }
        try {
            Invoke-DevRegistration $true
            foreach ($key in Get-DevRegistrationPaths) {
                if (Test-Path -LiteralPath $key) { throw "Registration still present: $key" }
            }
        } catch {
            Invoke-DevRegistration $false
            throw 'Unregistration failed. Re-registration was attempted; verify the installation and retry.'
        }
    }
    Restore-DevAudioProtection ([bool]$installed.SavedAudioFlagExists) $installed.SavedAudioFlagValue
    if (Test-Path -LiteralPath $Bin) { Remove-Item -LiteralPath $Bin -Recurse -Force }
    Remove-Item -LiteralPath $DevKey -Recurse
    Write-Output "Removed development binaries and registration. Configuration retained at $Config."
} finally {
    $lock.ReleaseMutex()
    $lock.Dispose()
}
