#Requires -Version 5.1
[CmdletBinding(SupportsShouldProcess, ConfirmImpact='High')]
param(
    [Parameter(Mandatory)][string]$PackageDirectory,
    [Parameter(Mandatory)][ValidatePattern('^[0-9A-Fa-f]{64}$')][string]$ManifestSha256,
    [switch]$RegistrationDiagnostics
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\DevApoLifecycle.ps1"
$PackageDirectory = (Resolve-Path -LiteralPath $PackageDirectory).Path
$manifest = Read-DevManifest $PackageDirectory $ManifestSha256
if (!$PSCmdlet.ShouldProcess($Root, 'Install approved x64 APO and set the original DisableProtectedAudioDG compatibility flag')) { return }
Assert-DevAdministrator
$lock = Lock-DevLifecycle
$rootCreated = $false
$configCreated = $false
$binCreated = $false
$keyCreated = $false
$registrationAttempted = $false
$audioChanged = $false
try {
    if (Test-Path -LiteralPath $DevKey) {
        $current = Get-ItemProperty -LiteralPath $DevKey
        if ($current.PersonalApoDev -eq 1 -and $current.InstallPath -eq $Bin -and $current.ConfigPath -eq $Config -and
            $current.PersonalApoManifest -eq $ManifestSha256 -and (Test-DevRegistration)) {
            Assert-DevRoot
            Assert-DevTree $Bin
            foreach ($name in ($Binaries + $Runtime)) {
                $file = Join-Path $Bin $name
                Assert-DevProtected $file
                if ((Get-FileHash -LiteralPath $file).Hash -ne $manifest.files.PSObject.Properties[$name].Value) {
                    throw "Installed file differs from approved package: $name"
                }
            }
            Write-Output 'The approved package is already installed.'
            return
        }
        throw 'Equalizer APO or a different/partial personalAPO installation already exists. No settings were overwritten.'
    }
    if (Test-Path -LiteralPath 'HKLM:\SOFTWARE\WOW6432Node\EqualizerAPO') { throw 'Existing 32-bit Equalizer APO installation.' }
    foreach ($key in Get-DevRegistrationPaths) {
        if (Test-Path -LiteralPath $key) { throw "Existing APO registration: $key" }
    }
    Assert-NoDevSlots
    if (Test-Path -LiteralPath $Root) { Assert-DevRoot }
    else {
        $null = New-Item -ItemType Directory -Path $Root
        $rootCreated = $true
        Set-DevAcl $Root $false
        [IO.File]::WriteAllText($Marker, 'personalAPO-Dev-v1')
        Set-DevOwner $Marker
    }
    if (Test-Path -LiteralPath $Bin) { throw 'Protected bin directory already exists. Resolve the previous operation first.' }
    if (!(Test-Path -LiteralPath $Config)) {
        $null = New-Item -ItemType Directory -Path $Config
        $configCreated = $true
        [IO.File]::WriteAllText((Join-Path $Config 'config.txt'), "# personalAPO development configuration`r`n")
        Set-DevOwner (Join-Path $Config 'config.txt')
        Set-DevAcl $Config $false
    } elseif ((Get-Item -LiteralPath $Config -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw 'Config directory must not be a reparse point.'
    }
    # Config is writable by design. Do not inspect or modify its contents as administrator.
    $null = New-Item -ItemType Directory -Path $Bin
    $binCreated = $true
    Set-DevAcl $Bin $false
    foreach ($name in ($Binaries + $Runtime)) {
        $destination = Join-Path $Bin $name
        $directory = Split-Path $destination
        if (!(Test-Path -LiteralPath $directory)) {
            $null = New-Item -ItemType Directory -Force -Path $directory
            Set-DevOwner $directory
            if ($directory -ne $Bin) { Set-DevOwner (Split-Path $directory) }
        }
        Copy-Item -LiteralPath (Join-Path $PackageDirectory $name) -Destination $destination
        Set-DevOwner $destination
        if ((Get-FileHash -LiteralPath $destination).Hash -ne $manifest.files.PSObject.Properties[$name].Value) {
            throw "Approved hash mismatch: $name"
        }
        Assert-DevAmd64 $destination
    }
    Assert-DevTree $Bin
    $audio = Get-Item -LiteralPath $AudioKey
    $oldExisted = $audio.GetValueNames() -contains 'DisableProtectedAudioDG'
    if ($oldExisted -and $audio.GetValueKind('DisableProtectedAudioDG') -ne 'DWord') {
        throw 'Existing audio protection flag has an unexpected type.'
    }
    $oldValue = $audio.GetValue('DisableProtectedAudioDG', 0)
    $null = New-Item -Path $DevKey
    $keyCreated = $true
    New-ItemProperty -LiteralPath $DevKey -Name PersonalApoDev -PropertyType DWord -Value 1 | Out-Null
    New-ItemProperty -LiteralPath $DevKey -Name PersonalApoManifest -Value $ManifestSha256 | Out-Null
    New-ItemProperty -LiteralPath $DevKey -Name InstallPath -Value $Bin | Out-Null
    New-ItemProperty -LiteralPath $DevKey -Name ConfigPath -Value $Config | Out-Null
    New-ItemProperty -LiteralPath $DevKey -Name SavedAudioFlagExists -PropertyType DWord -Value ([int]$oldExisted) | Out-Null
    New-ItemProperty -LiteralPath $DevKey -Name SavedAudioFlagValue -PropertyType DWord -Value $oldValue | Out-Null
    New-ItemProperty -LiteralPath $AudioKey -Name DisableProtectedAudioDG -PropertyType DWord -Value 1 -Force | Out-Null
    $audioChanged = $true
    $registrationAttempted = $true
    Invoke-DevRegistration $false -Diagnostic:$RegistrationDiagnostics
    if (!(Test-DevRegistration)) { throw 'The new APO registration could not be verified.' }
    if ($configCreated) { Set-DevAcl $Config $true }
    Write-Output "Registered development APO at $Bin. Select devices separately. Audio playback remains unverified."
} catch {
    $failure = $_
    try {
        if ($registrationAttempted) {
            $remaining = @(Get-DevRegistrationPaths | Where-Object { Test-Path -LiteralPath $_ })
            if ($remaining.Count) {
                Write-Host "Rollback: invoking DLL unregistration for recorded registration keys: $($remaining -join ', ')"
                try {
                    Invoke-DevRegistration $true -Diagnostic:$RegistrationDiagnostics
                } finally {
                    $remaining = @(Get-DevRegistrationPaths | Where-Object { Test-Path -LiteralPath $_ })
                    if ($remaining.Count) { Write-Warning "Remaining registration keys: $($remaining -join ', ')" }
                }
                if ($remaining.Count) { throw 'DLL unregistration left registration keys.' }
            } else {
                Write-Host 'Rollback: no APO or COM registration keys were found.'
            }
        }
        if ($audioChanged) { Restore-DevAudioProtection $oldExisted $oldValue }
        if ($keyCreated) { Remove-Item -LiteralPath $DevKey -Recurse }
        if ($binCreated) { Remove-Item -LiteralPath $Bin -Recurse -Force }
        if ($configCreated) {
            Assert-DevTree $Config
            Remove-Item -LiteralPath $Config -Recurse -Force
        }
        if ($rootCreated) {
            if (Test-Path -LiteralPath $Marker) { Remove-Item -LiteralPath $Marker }
            Remove-Item -LiteralPath $Root
        }
    } catch { throw "Install failed: $failure. Rollback stopped: $_. Protected files were retained where still present." }
    Write-Host 'Rollback: completed cleanup of changes tracked by this attempt.'
    throw $failure
} finally {
    $lock.ReleaseMutex()
    $lock.Dispose()
}
