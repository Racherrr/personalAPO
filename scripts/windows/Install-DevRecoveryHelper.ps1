#Requires -Version 5.1
[CmdletBinding(SupportsShouldProcess, ConfirmImpact='High')]
param(
    [Parameter(Mandatory)][string]$Binary,
    [Parameter(Mandatory)][ValidatePattern('^[0-9a-fA-F]{64}$')][string]$Sha256
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\DevApoLifecycle.ps1"
$source = (Resolve-Path -LiteralPath $Binary).Path
$target = Join-Path $Bin 'PersonalApoRecovery.exe'
if (!$PSCmdlet.ShouldProcess($target, 'Install approved manual recovery tool')) { return }
Assert-DevAdministrator
$lock = Lock-DevLifecycle
try {
    Assert-DevRoot
    Assert-DevProtected $Bin
    if (!(Test-DevRegistration) -or (Get-ItemProperty -LiteralPath $DevKey).PersonalApoDev -ne 1) {
        throw 'A registered development APO installation is required.'
    }
    if (Test-Path -LiteralPath $target) {
        Assert-DevProtected $target
        if ((Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -ne $Sha256) {
            throw 'The existing recovery helper differs. It was left in place.'
        }
        return
    }
    $candidate = Join-Path $Bin ('recovery-' + [guid]::NewGuid().ToString('N') + '.tmp')
    try {
        Copy-Item -LiteralPath $source -Destination $candidate
        Set-DevOwner $candidate
        Assert-DevProtected $candidate
        Assert-DevAmd64 $candidate
        if ((Get-FileHash -LiteralPath $candidate -Algorithm SHA256).Hash -ne $Sha256) {
            throw 'The recovery helper does not match the approved SHA-256.'
        }
        Move-Item -LiteralPath $candidate -Destination $target
    } finally {
        if (Test-Path -LiteralPath $candidate) { Remove-Item -LiteralPath $candidate }
    }
} finally {
    $lock.ReleaseMutex()
    $lock.Dispose()
}
