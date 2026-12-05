#Requires -Version 5.1
[CmdletBinding()]
param(
    [Parameter(Mandatory)][guid]$EndpointGuid,
    [ValidateSet('Render','Capture')][string]$Direction = 'Render',
    [switch]$Recovery
)
$ErrorActionPreference = 'Stop'
if ($env:OS -ne 'Windows_NT' -or ![Environment]::Is64BitProcess) { throw 'Use native Windows x64 PowerShell.' }

$guid = $EndpointGuid.ToString('B')
$app = Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\EqualizerAPO' -ErrorAction SilentlyContinue
$config = if ($app.ConfigPath) { Join-Path $app.ConfigPath 'config.txt' }
$endpoint = "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\$Direction\$guid"
[pscustomobject]@{
    Direction = $Direction
    EndpointGuid = $guid
    DeviceState = Get-ItemPropertyValue -LiteralPath $endpoint -Name DeviceState -ErrorAction SilentlyContinue
    ConfigFile = $config
    ConfigReadableByCaller = [bool]($config -and (Test-Path -LiteralPath $config -PathType Leaf))
    EnableTrace = $app.EnableTrace
} | Format-List

if ($config -and (Test-Path -LiteralPath $config -PathType Leaf)) {
    Select-String -LiteralPath $config -Pattern '^\s*(Device|Preamp|Stage)\s*:' | ForEach-Object { $_.Line }
}

$fx = Get-Item -LiteralPath "$endpoint\FxProperties" -ErrorAction SilentlyContinue
if ($fx) {
    $effects = [ordered]@{}
    $names = @($fx.GetValueNames())
    $prefix = '{d04e05a6-594b-4fb6-a80d-01af5eed7d1d}'
    foreach ($slot in 1,2,5,6,7,13,14,15) {
        $valueName = "$prefix,$slot"
        $effects["FX slot $slot"] = if ($names -contains $valueName) {
            "$($fx.GetValueKind($valueName)): $($fx.GetValue($valueName) -join ', ')"
        } else { '(absent)' }
    }
    $prefix = '{d3993a3f-99c2-4402-b5ec-a92a0367664b}'
    foreach ($mode in 5,6,7) { $effects["Processing modes $mode"] = $fx.GetValue("$prefix,$mode") -join ', ' }
    $effects['Disable enhancements'] = $fx.GetValue('{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},5')
    [pscustomobject]$effects | Format-List
} else { Write-Warning 'Endpoint FX properties are absent or inaccessible.' }

foreach ($id in '{EACD2258-FCAC-4FF4-B36D-419E924A6D79}', '{EC1CC9CE-FAED-4822-828A-82A81A6F018F}') {
    $classes = 'HKLM:\SOFTWARE\Classes'
    $com = Get-Item -LiteralPath "$classes\CLSID\$id\InprocServer32" -ErrorAction SilentlyContinue
    $binary = if ($com) { $com.GetValue('') }
    [pscustomobject]@{
        Apo = $id
        RegistrationKey = Test-Path -LiteralPath "$classes\AudioEngine\AudioProcessingObjects\$id"
        Dll = $binary
        DllExists = [bool]($binary -and (Test-Path -LiteralPath $binary -PathType Leaf))
    } | Format-List
}

if ($Recovery) {
    $targetPath = Join-Path $env:LOCALAPPDATA 'personalAPO\Manager\targets.txt'
    try {
        $item = Get-Item -LiteralPath $targetPath
        if ($item.Length -gt 4MB) { throw 'Target file exceeds the diagnostic size limit.' }
        $rows = @(Get-Content -LiteralPath $targetPath -Encoding Unicode)
        if ($rows[0] -ne 'personalAPO-targets-v4') { throw 'Expected target format v4.' }
        $kind = if ($Direction -eq 'Capture') { 'I' } else { 'O' }
        foreach ($row in $rows) {
            $columns = $row -split "`t"
            if ($columns.Count -ne 15 -or $columns[0] -ne $kind -or $columns[5] -ne $guid) { continue }
            [pscustomobject]@{
                RecoveryMode = $rows[1]; EndpointId = $columns[1]; StoredSlotMask = $columns[2]
                Intent = $columns[3]; LogicalId = $columns[4]; StableId = $columns[6]
                ContainerId = $columns[7]; Parent = $columns[8]; Physical = $columns[9]
                HardwareIds = $columns[10]; InterfaceFunction = $columns[11]
                UniqueIdCapability = $columns[12]; UsbInstanceSuffix = $columns[13]; Pending = $columns[14]
            } | Format-List
        }
    } catch { Write-Warning "Could not read target identity: $($_.Exception.Message)" }

    $directory = Join-Path $env:ProgramFiles 'personalAPO-Dev\bin'
    $receipt = Join-Path $directory "$($Direction.ToLowerInvariant())-$guid.r1"
    try {
        $item = Get-Item -LiteralPath $receipt
        if ($item.Length -gt 64KB -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw 'Unexpected receipt size or path.'
        }
        $acl = Get-Acl -LiteralPath $receipt
        $data = @(Get-Content -LiteralPath $receipt -Encoding Unicode)
        if ($data.Count -ne 13 -or $data[0] -ne 'R1-v1') { throw 'Expected protected receipt format R1-v1.' }
        [pscustomobject]@{
            Receipt = $receipt; Owner = $acl.Owner; Access = $acl.AccessToString
            MaskAttemptsTimestamp = $data[1]; Sid = $data[2]; EndpointId = $data[3]; StableId = $data[4]
            ContainerId = $data[5]; Parent = $data[6]; Physical = $data[7]; HardwareIds = $data[8]
            InterfaceFunction = $data[9]; UniqueIdCapability = $data[10]; UsbInstanceSuffix = $data[11]
            HistoryDigest = $data[12]
        } | Format-List
    } catch { Write-Warning "Protected receipt unavailable: $($_.Exception.Message)" }
    $history = Get-ItemProperty -LiteralPath ('HKLM:\SOFTWARE\EqualizerAPO\Child APOs\' + $guid) -ErrorAction SilentlyContinue
    Write-Output "Upstream install history version: $($history.Version)"
    if ($history) {
        [pscustomobject]@{ PreMixChild = $history.PreMixChild; PostMixChild = $history.PostMixChild
            AllowSilentBufferModification = $history.AllowSilentBufferModification
            DisableAutomaticAdjustment = $history.DisableAutomaticAdjustment } | Format-List
        foreach ($slot in 1,2,5,6,7) {
            $value = $history.PSObject.Properties["{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},$slot"]
            if ($value) { Write-Output "Recorded previous FX slot ${slot}: $($value.Value)" }
        }
    }
}

$logs = @(
    (Join-Path $env:windir 'ServiceProfiles\LocalService\AppData\Local\Temp\EqualizerAPO.log')
    (Join-Path $env:windir 'Temp\EqualizerAPO.log')
    (Join-Path $env:TEMP 'EqualizerAPO.log')
) | Select-Object -Unique
foreach ($log in $logs) {
    try {
        if (Test-Path -LiteralPath $log -PathType Leaf -ErrorAction Stop) {
            Write-Output "Recent log: $log"
            Get-Content -LiteralPath $log -Tail 30 -ErrorAction Stop
        }
    } catch {
        Write-Warning "Could not read log '$log': $($_.Exception.Message)"
    }
}
Write-Output 'Disk, registry and logs are snapshots. Verify playback separately.'
