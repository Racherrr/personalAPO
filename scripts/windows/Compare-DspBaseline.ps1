#Requires -Version 5.1
[CmdletBinding()]
param(
    [string]$RunDirectory,
    [ValidateRange(0,100)][double]$RelativeTolerancePercent = 10,
    [ValidateRange(0,1000)][double]$AbsoluteToleranceMs = 0.02,
    [switch]$Archive
)
$ErrorActionPreference = 'Stop'
$baseline = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'baseline\original-20261129.json') -Raw | ConvertFrom-Json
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

function Read-BaselineRun($Directory) {
    $csv = Join-Path $Directory 'measurements.csv'
    $json = Join-Path $Directory 'metadata.json'
    if (!(Test-Path -LiteralPath $csv -PathType Leaf) -or !(Test-Path -LiteralPath $json -PathType Leaf)) {
        throw 'measurements.csv와 metadata.json이 필요합니다.'
    }
    $metadata = Get-Content -LiteralPath $json -Raw | ConvertFrom-Json
    $issues = @(
        foreach ($field in 'sdk','toolset','sampleRate','channels','blockFrames','trials','warmupTrialsPerScenario') {
            if ($metadata.$field -ne $baseline.$field) { "$field | 기대: $($baseline.$field) | 실제: $($metadata.$field)" }
        }
        $cpu = @($metadata.cpu)
        $normalizedCpu = ([string]$cpu[0]).Trim() -replace '\s+\d+-Core Processor$',''
        if ($cpu.Count -ne 1 -or $normalizedCpu -ne $baseline.cpu) {
            "CPU | 기대: $($baseline.cpu) | 실제: $($cpu -join ', ')"
        }
        $windows = ([string]$metadata.windowsVersion).Trim() -replace '^Microsoft Windows NT\s+',''
        if ($windows -ne $baseline.windowsVersion) {
            "Windows 버전 | 기대: $($baseline.windowsVersion) | 실제: $($metadata.windowsVersion)"
        }
        $power = ([string]$metadata.activePowerScheme).Trim()
        $guid = [regex]::Match($power,'(?i)\b[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}\b').Value
        if (($guid -and $guid -ne $baseline.powerSchemeGuid) -or
            (!$guid -and $power -notin 'High performance','고성능')) {
            "전원 구성 | 기대: $($baseline.powerSchemeGuid) (고성능) | 실제: $power"
        }
    )
    if ($issues.Count) { throw ($issues -join [Environment]::NewLine) }
    if ($null -eq $metadata.gitStatus -or $metadata.gitStatus -ne '' -or $metadata.sourceCommit -notmatch '^[0-9a-f]{40}$') {
        throw '깨끗한 작업 트리의 커밋이 기록된 측정이 필요합니다.'
    }

    $rows = @(Import-Csv -LiteralPath $csv)
    if ($rows.Count -ne $scenarios.Count * ($baseline.trials + $baseline.warmupTrialsPerScenario)) {
        throw '측정 행 수가 기준과 다릅니다.'
    }
    foreach ($scenario in $scenarios) {
        $case = @($rows | Where-Object { $_.scenario -ceq $scenario } | Sort-Object { [int]$_.trial })
        if (($case.trial -join ',') -ne ((0..$baseline.trials) -join ',')) {
            throw "측정 반복 번호가 올바르지 않습니다: $scenario"
        }
        foreach ($row in $case) {
            foreach ($pair in @(@('sample_rate','sampleRate'), @('channels','channels'),
                                @('block_frames','blockFrames'), @('frames','frames'))) {
                if ($row.($pair[0]) -ne $baseline.($pair[1])) {
                    throw "$scenario trial $($row.trial) $($pair[0]) | 기대: $($baseline.($pair[1])) | 실제: $($row.($pair[0]))"
                }
            }
            $null = Read-MeasurementNumber $row.init_ms
            $null = Read-MeasurementNumber $row.processing_ms
            if ($row.passed -notin 'true','false') { throw "정확도 판정 누락: $scenario trial $($row.trial)" }
            if ($row.passed -eq 'true') { $null = Read-MeasurementNumber $row.max_abs_error }
        }
    }
    return $rows
}

$scenarios = @($baseline.measurements.PSObject.Properties.Name)
if (!$RunDirectory) {
    $root = Join-Path (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path 'build-dsp-baseline'
    if (!(Test-Path -LiteralPath $root -PathType Container)) { throw "측정 폴더가 없습니다: $root" }
    # Run directory names start with the local measurement timestamp.
    foreach ($candidate in (Get-ChildItem -LiteralPath $root -Directory | Sort-Object Name -Descending)) {
        try {
            $rows = @(Read-BaselineRun $candidate.FullName)
            $RunDirectory = $candidate.FullName
            break
        } catch { Write-Warning "$($candidate.Name) 제외: $($_.Exception.Message)" }
    }
    if (!$RunDirectory) { throw '기준 조건과 일치하는 유효한 측정 결과가 없습니다.' }
}
Write-Host "비교 대상: $RunDirectory"
$csvPath = Join-Path $RunDirectory 'measurements.csv'
$metadataPath = Join-Path $RunDirectory 'metadata.json'
if ($Archive) {
    if (!(Test-Path -LiteralPath $csvPath -PathType Leaf) -or !(Test-Path -LiteralPath $metadataPath -PathType Leaf)) {
        throw '보관하려면 measurements.csv와 metadata.json이 모두 있어야 합니다.'
    }
    $archiveRoot = Join-Path (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path 'build-dsp-baseline-archive'
    $directory = New-Item -ItemType Directory -Path (Join-Path $archiveRoot ([guid]::NewGuid().ToString()))
    Copy-Item -LiteralPath $csvPath,$metadataPath -Destination $directory.FullName
    Write-Host "원본 바이트 보존 (로컬 전용, 메타데이터에 절대 경로 포함): $($directory.FullName)"
}

if (!$rows) { $rows = @(Read-BaselineRun $RunDirectory) }

$accuracyFailed = $false
$slowdown = $false
$results = foreach ($scenario in $scenarios) {
    $case = @($rows | Where-Object { $_.scenario -ceq $scenario } | Sort-Object { [int]$_.trial })
    foreach ($row in $case) {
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
            Scenario=$scenario; Metric=$metric[0]; BaselineMs=('{0:F6}' -f $reference); MedianMs=('{0:F6}' -f $median)
            DeltaMs=('{0:F6}' -f $delta); MadMs=('{0:F6}' -f $mad); MarginMs=('{0:F6}' -f $margin)
            Result=$(if ($regression -and $reference -lt 0.1) { 'SHORT_RETEST' } elseif ($regression) { 'RETEST' } else { 'WITHIN_MARGIN' })
        }
    }
}
$results | Format-Table -AutoSize | Out-String -Width 160 | Write-Host
if ($accuracyFailed) { Write-Warning '정확도 실패가 있습니다. 종료 코드 2.'; exit 2 }
if ($slowdown) { Write-Warning '성능 저하 후보입니다. 같은 조건에서 다시 측정하십시오. 종료 코드 3.'; exit 3 }
Write-Host '정확도 PASS, 성능 저하 후보 없음.'
