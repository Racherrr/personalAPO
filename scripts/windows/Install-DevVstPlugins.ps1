#Requires -Version 5.1
[CmdletBinding(SupportsShouldProcess, ConfirmImpact='High')]
param([Parameter(Mandatory)][string]$SourceDirectory)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\DevApoLifecycle.ps1"
$approved = [ordered]@{
    'LoudMax64.dll' = 'dccfa0708e5944ea9e6b8d742c90891e5f899734ad0056c829e318e729749921'
    'rnnoise/vst/rnnoise_mono.dll' = '69efb1dc3633f4dc7c05aab6b6d74d9d61d1e7b41e0a8bbeeeaf621d43946d33'
    'ATKExpander x64.dll' = '6fc1962706a338a3b0abd1c80163d6ab3f54fe0dd5b0d8351cb39f2e4d5538fc'
    'ReverbSolo.dll' = 'fc1547a46565286351f82ec924346146ea8c65f81c800999e103b4315d377b5a'
    'GSnap.dll' = '287606a1f76bdb7b66234b708ac1ad9729b918c83d1c272e5a74cb96453afc27'
}
$source = (Resolve-Path -LiteralPath $SourceDirectory).Path
$target = Join-Path $Bin 'VSTPlugins'
if (!$PSCmdlet.ShouldProcess($target, 'Stage five hash-pinned VST2 DLLs from the supplied archive')) { return }
Assert-DevAdministrator
$lock = Lock-DevLifecycle
try {
    Assert-DevRoot
    Assert-DevProtected $Bin
    if (!(Test-DevRegistration) -or (Get-ItemProperty -LiteralPath $DevKey).PersonalApoDev -ne 1) {
        throw 'A registered development APO installation is required.'
    }
    foreach ($name in $approved.Keys) {
        $file = Join-Path $source $name
        if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $approved[$name]) {
            throw "Unexpected SHA-256: $name"
        }
    }
    if (Test-Path -LiteralPath $target) {
        Assert-DevTree $target
        foreach ($name in $approved.Keys) {
            if ((Get-FileHash -LiteralPath (Join-Path $target $name) -Algorithm SHA256).Hash -ne $approved[$name]) {
                throw "Existing VST directory differs: $name"
            }
        }
        Write-Output 'The archive VST set is already staged.'
        return
    }
    $temp = Join-Path $Bin ('VSTPlugins-' + [guid]::NewGuid().ToString('N'))
    $null = New-Item -ItemType Directory -Path $temp
    try {
        Set-DevAcl $temp $false
        foreach ($sub in 'rnnoise','rnnoise/vst') {
            $dir = Join-Path $temp $sub
            $null = New-Item -ItemType Directory -Path $dir
            Set-DevOwner $dir
        }
        foreach ($name in $approved.Keys) {
            $file = Join-Path $temp $name
            Copy-Item -LiteralPath (Join-Path $source $name) -Destination $file
            Set-DevOwner $file
            if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $approved[$name]) {
                throw "Copied file hash changed: $name"
            }
            Assert-DevAmd64 $file
        }
        Assert-DevTree $temp
        Rename-Item -LiteralPath $temp -NewName 'VSTPlugins'
    } finally {
        if (Test-Path -LiteralPath $temp) { Remove-Item -LiteralPath $temp -Recurse -Force }
    }
    Write-Output 'Files staged. Approve each plug-in in personalAPO before first use.'
} finally {
    $lock.ReleaseMutex()
    $lock.Dispose()
}
