#Requires -Version 5.1
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$RunDirectory,
    [ValidateRange(0,100)][double]$RelativeTolerancePercent = 10,
    [ValidateRange(0,1000)][double]$AbsoluteToleranceMs = 0.02,
    [switch]$Archive
)
$ErrorActionPreference = 'Stop'
$baseline = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'baseline\original-20261129.json') -Raw | ConvertFrom-Json
$csvPath = Join-Path $RunDirectory 'measurements.csv'
$metadataPath = Join-Path $RunDirectory 'metadata.json'
if (!(Test-Path -LiteralPath $csvPath -PathType Leaf) -or !(Test-Path -LiteralPath $metadataPath -PathType Leaf)) {
    throw '측정 폴더에 measurements.csv와 metadata.json이 필요합니다.'
}
if ($Archive) {
    $archiveRoot = Join-Path (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path 'build-dsp-baseline-archive'
    $directory = New-Item -ItemType Directory -Path (Join-Path $archiveRoot ([guid]::NewGuid().ToString()))
    Copy-Item -LiteralPath $csvPath,$metadataPath -Destination $directory.FullName
    Write-Host "원본 바이트 보존 (로컬 전용, 메타데이터에 절대 경로 포함): $($directory.FullName)"
}

$metadata = Get-Content -LiteralPath $metadataPath -Raw | ConvertFrom-Json
foreach ($field in 'sdk','toolset','sampleRate','channels','blockFrames','trials','warmupTrialsPerScenario') {
    if ($metadata.$field -ne $baseline.$field) { throw "기준과 측정 조건이 다릅니다: $field" }
}
if (@($metadata.cpu).Count -ne 1 -or $metadata.cpu[0].ToString().Trim() -ne $baseline.cpu -or
    $metadata.windowsVersion -notmatch ('(?:^|\s)' + [regex]::Escape($baseline.windowsVersion) + '$') -or
    $metadata.activePowerScheme -notmatch '8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c|High performance|고성능') {
    throw 'CPU, Windows 버전 또는 전원 구성이 기준과 다르거나 확인할 수 없습니다.'
}
if ($null -eq $metadata.gitStatus -or $metadata.gitStatus -ne '' -or $metadata.sourceCommit -notmatch '^[0-9a-f]{40}$') {
    throw '깨끗한 작업 트리의 커밋이 기록된 측정이 필요합니다.'
}

function Read-MeasurementNumber([string]$Value) {
    $parsed = [double]::NaN
    if (![double]::TryParse($Value,[Globalization.NumberStyles]::Float,
            [Globalization.CultureInfo]::InvariantCulture,[ref]$parsed) -or
        [double]::IsNaN($parsed) -or [double]::IsInfinity($parsed) -or $parsed -lt 0) {
        throw "유효한 수치가 아닙니다: $Value"
    }
    return $parsed
}

function Get-Median([double[]]$Values) {
    $ordered = @($Values | Sort-Object)
    $middle = [int][Math]::Floor($ordered.Count / 2)
    if ($ordered.Count % 2) { return $ordered[$middle] }
    return ($ordered[$middle-1] + $ordered[$middle]) / 2
}

$rows = @(Import-Csv -LiteralPath $csvPath)
$scenarios = @($baseline.measurements.PSObject.Properties.Name)
if ($rows.Count -ne $scenarios.Count * ($baseline.trials + $baseline.warmupTrialsPerScenario)) {
    throw '측정 행 수가 기준과 다릅니다.'
}
$accuracyFailed = $false
$slowdown = $false
$results = foreach ($scenario in $scenarios) {
    $case = @($rows | Where-Object { $_.scenario -ceq $scenario } | Sort-Object { [int]$_.trial })
    if (($case.trial -join ',') -ne ((0..$baseline.trials) -join ',')) {
        throw "측정 반복 번호가 올바르지 않습니다: $scenario"
    }
    foreach ($row in $case) {
        if ($row.sample_rate -ne $baseline.sampleRate -or $row.channels -ne $baseline.channels -or
            $row.block_frames -ne $baseline.blockFrames -or $row.frames -ne $baseline.frames) {
            throw "CSV 측정 조건이 기준과 다릅니다: $scenario / $($row.trial)"
        }
        if ($row.passed -ne 'true' -or (Read-MeasurementNumber $row.max_abs_error) -gt 2e-5) {
            $accuracyFailed = $true
        }
    }
    foreach ($metric in @(@('init_ms','initMs'), @('processing_ms','processingMs'))) {
        $samples = @($case | Select-Object -Skip $baseline.warmupTrialsPerScenario | ForEach-Object {
            Read-MeasurementNumber $_.($metric[0])
        })
        $median = Get-Median $samples
        $mad = Get-Median @($samples | ForEach-Object { [Math]::Abs($_ - $median) })
        $reference = $baseline.measurements.$scenario.($metric[1])
        $margin = [Math]::Max([Math]::Max($AbsoluteToleranceMs,$reference * $RelativeTolerancePercent / 100),3 * $mad)
        $delta = $median - $reference
        $regression = $delta -gt $margin
        if ($regression) { $slowdown = $true }
        [pscustomobject]@{
            Scenario=$scenario; Metric=$metric[0]; BaselineMs=$reference; MedianMs=$median
            DeltaMs=[Math]::Round($delta,8); MadMs=[Math]::Round($mad,8); MarginMs=[Math]::Round($margin,8)
            Result=$(if ($regression) { 'RETEST' } else { 'WITHIN_MARGIN' })
        }
    }
}
$results | Format-Table -AutoSize
if ($accuracyFailed) { Write-Warning '정확도 실패가 있습니다. 종료 코드 2.'; exit 2 }
if ($slowdown) { Write-Warning '성능 저하 후보입니다. 같은 조건에서 다시 측정하십시오. 종료 코드 3.'; exit 3 }
Write-Host '정확도 PASS, 성능 저하 후보 없음.'
