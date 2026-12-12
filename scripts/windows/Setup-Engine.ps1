#Requires -Version 5.1
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidateSet('Verify','Install','Remove','Rollback')][string]$Action,
    [Parameter(Mandatory)][ValidatePattern('^[a-fA-F0-9]{64}$')][string]$ManifestHash,
    [Parameter(Mandatory)][ValidatePattern('^[a-fA-F0-9]{64}$')][string]$HelperHash
)
$ErrorActionPreference = 'Stop'
$env:PSModulePath = Join-Path $PSHOME 'Modules'
Import-Module "$PSHOME\Modules\Microsoft.PowerShell.Utility\Microsoft.PowerShell.Utility.psd1" -ErrorAction Stop
. "$PSScriptRoot\DevApoLifecycle.ps1"
$ownerTag = 'personalAPO.Setup.v1'
$helper = 'PersonalApoRecovery.exe'
$payload = Join-Path $PSScriptRoot 'payload'

function Test-Payload {
    $manifest = Read-DevManifest $payload $ManifestHash
    foreach ($name in ($Binaries + $Runtime + $helper)) {
        $expected = if ($name -eq $helper) { $HelperHash } else { $manifest.files.PSObject.Properties[$name].Value }
        $file = Join-Path $payload $name
        if ((Get-FileHash -LiteralPath $file).Hash -ne $expected) { throw "파일 검증 실패: $name" }
        Assert-DevAmd64 $file
    }
}

function Assert-ExistingEngine {
    Assert-DevRoot
    Assert-DevTree $Bin
    $state = Get-ItemProperty -LiteralPath $DevKey
    if ($state.PersonalApoDev -ne 1 -or $state.InstallPath -ne $Bin -or
        $state.ConfigPath -ne $Config -or !(Test-Path -LiteralPath $Config -PathType Container) -or
        !(Test-DevRegistration)) { throw '기존 엔진의 등록 상태 또는 설정 경로가 올바르지 않습니다.' }
    foreach ($name in ($Binaries + $Runtime + $helper)) {
        Assert-DevAmd64 (Join-Path $Bin $name)
    }
}

function Install-Engine {
    Test-Payload
    if (Test-Path -LiteralPath $DevKey) {
        Assert-ExistingEngine
        return
    }
    & "$PSScriptRoot\Install-DevApo.ps1" -PackageDirectory $payload -ManifestSha256 $ManifestHash -Confirm:$false
    try {
        & "$PSScriptRoot\Install-DevRecoveryHelper.ps1" -Binary (Join-Path $payload $helper) -Sha256 $HelperHash -Confirm:$false
        Assert-ExistingEngine
        New-ItemProperty -LiteralPath $DevKey -Name PersonalApoSetupOwner -Value $ownerTag | Out-Null
    } catch {
        $failure = $_
        & "$PSScriptRoot\Uninstall-DevApo.ps1" -Confirm:$false
        throw $failure
    }
}

function Get-DetachRequests {
    $child = Join-Path $DevKey 'Child APOs'
    if (!(Test-Path -LiteralPath $child)) { return }
    $key = Get-Item -LiteralPath $child
    if ($key.ValueCount) { throw '장치 관리에서 이전 형식의 장치 등록을 먼저 해제하세요.' }
    foreach ($id in $key.GetSubKeyNames()) {
        if ($id -notmatch '^\{[a-f0-9]{8}-[a-f0-9]{4}-[a-f0-9]{4}-[a-f0-9]{4}-[a-f0-9]{12}\}$') {
            throw '등록된 장치 정보를 확인하세요.'
        }
        $endpoints = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio'
        $output = Test-Path -LiteralPath "$endpoints\Render\$id"
        $inputDevice = Test-Path -LiteralPath "$endpoints\Capture\$id"
        if ($output -eq $inputDevice) { throw "장치 관리에서 등록을 먼저 해제하세요. $id" }
        if ($output) { "O,$id,1,0,k" } else { "I,$id,1,0,k" }
    }
}

function Assert-Removable {
    Assert-ExistingEngine
    $state = Get-ItemProperty -LiteralPath $DevKey
    if ($state.PersonalApoSetupOwner -ne $ownerTag -or $state.SavedAudioFlagExists -notin 0,1 -or
        $null -eq $state.SavedAudioFlagValue) { throw '설치 기록을 검증할 수 없습니다.' }
    $known = ($Binaries + $Runtime + $helper) -replace '/', '\'
    foreach ($file in Get-ChildItem -LiteralPath $Bin -Force -File -Recurse) {
        $name = $file.FullName.Substring($Bin.Length + 1)
        if ($name -notin $known -and $name -notin 'boot-r1.v1','boot-benchmark.csv' -and
            $name -notmatch '^(render|capture)-\{[0-9a-f-]{36}\}\.r1$') {
            throw "추가 파일이 있습니다. 복구 작업을 마치거나 별도 플러그인을 백업하여 옮긴 후 다시 시도하세요. $name"
        }
    }
}

function Remove-Engine {
    Assert-Removable
    $rows = @(Get-DetachRequests)
    if ($rows.Count -gt 64) { throw '장치 관리에서 등록을 먼저 해제하세요.' }
    if ((Test-Path -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Services\PersonalApoBootRecovery') -or
        (Test-Path -LiteralPath "$Bin\boot-r1.v1")) {
        $sid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
        $session = [Diagnostics.Process]::GetCurrentProcess().SessionId
        $proc = Start-Process -FilePath "$Bin\$helper" -ArgumentList "--boot-disable $sid $session" -WorkingDirectory $Bin -Wait -PassThru
        if ($proc.ExitCode) { throw '부팅 자동 복구 해제를 완료하지 못해 제거를 중단했습니다.' }
    }
    if ($rows.Count) {
        $proc = Start-Process -FilePath "$Bin\DeviceSelector.exe" -ArgumentList ('--personalapo-batch ' + ($rows -join ';')) -WorkingDirectory $Bin -Wait -PassThru
        if ($proc.ExitCode) { throw '장치 등록 해제를 완료하지 못했습니다. 장치 관리에서 상태를 확인하세요.' }
    }
    $lock = Lock-DevLifecycle
    try {
        Assert-NoDevSlots
        Assert-Removable
        foreach ($file in Get-ChildItem -LiteralPath $Bin -Force -File -Recurse) {
            try {
                $stream = [IO.File]::Open($file.FullName,'Open','ReadWrite','None')
                $stream.Dispose()
            } catch { throw "파일이 사용 중입니다. 앱을 닫거나 Windows를 다시 시작한 후 제거를 재시도하세요. $($file.Name)" }
        }
        & "$PSScriptRoot\Uninstall-DevApo.ps1" -Confirm:$false
    } finally { $lock.ReleaseMutex(); $lock.Dispose() }
}

if (![Environment]::Is64BitProcess) { throw 'Windows x64 PowerShell required.' }
if ($Action -eq 'Verify') { Test-Payload; return }
try {
    Assert-DevAdministrator
    if ($Action -eq 'Remove' -and $PSScriptRoot -ne (Join-Path $env:ProgramFiles 'personalAPO\maintenance')) { throw '설치 위치가 올바르지 않습니다.' }
    if ($Action -eq 'Rollback') {
        Assert-Removable
        $state = Get-ItemProperty -LiteralPath $DevKey
        if ($state.PersonalApoSetupOwner -ne $ownerTag -or $state.PersonalApoManifest -ne $ManifestHash) { throw '설치 기록 불일치' }
        & "$PSScriptRoot\Uninstall-DevApo.ps1" -Confirm:$false
        return
    }
    if (Get-Process -Name personalAPO,PersonalApoUI,DeviceSelector -ErrorAction SilentlyContinue) {
        throw '편집기와 장치 관리 창을 닫고 트레이 메뉴에서 personalAPO를 종료한 뒤 다시 시도하세요.'
    }
    if ($Action -eq 'Remove') {
        # The signed-in user's approval dialogs run in separate processes with their own lifecycle lock.
        Remove-Engine
    } else {
        $guard = Lock-DevLifecycle
        try { Install-Engine } finally { $guard.ReleaseMutex(); $guard.Dispose() }
    }
} catch {
    Add-Type -AssemblyName System.Windows.Forms
    [void][Windows.Forms.MessageBox]::Show($_.Exception.Message, 'personalAPO', 'OK', 'Error')
    exit 1
}
