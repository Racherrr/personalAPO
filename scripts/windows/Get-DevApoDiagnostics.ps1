#Requires -Version 5.1
[CmdletBinding()]
param(
    [Parameter(Mandatory)][guid]$EndpointGuid,
    [ValidateSet('Render','Capture')][string]$Direction = 'Render'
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
    $prefix = '{d04e05a6-594b-4fb6-a80d-01af5eed7d1d}'
    foreach ($slot in 1,2,5,6,7,13,14,15) {
        $effects["FX slot $slot"] = $fx.GetValue("$prefix,$slot") -join ', '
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
