#Requires -Version 5.1
[CmdletBinding(SupportsShouldProcess, ConfirmImpact='High')]
param([switch]$Approved)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\BuildEnvironment.ps1"
Assert-Windows
if ($WhatIfPreference) {
    if (Get-TclapHeader) {
        Write-Host '[건너뜀] TCLAP 1.2.4 헤더가 이미 있습니다.'
    } else {
        $null = $PSCmdlet.ShouldProcess($TclapDirectory, "TCLAP 1.2.4 ($TclapRevision) 내려받기")
    }
    return
}
$log = New-BuildLog 'install'
$header = Get-TclapHeader
if ($header) {
    Write-BuildLog $log "[건너뜀] TCLAP 1.2.4 헤더 발견: $header"
    return
}

Write-BuildLog $log '자동 설치 항목은 Benchmark용 TCLAP 1.2.4입니다. 다른 항목은 환경 점검 결과 및 문서를 참조하십시오.'
if (!$Approved) {
    Write-BuildLog $log '계획 확인 후 -Approved로 실행하십시오.'
    return
}
if (!$PSCmdlet.ShouldProcess($TclapDirectory, "TCLAP 1.2.4 ($TclapRevision) 내려받기")) { return }
$git = Get-Command git.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
if (!$git) { throw 'Git for Windows가 필요합니다. https://git-scm.com/download/win' }
if (Test-Path -LiteralPath $TclapDirectory) {
    throw "대상 폴더가 이미 있으며 헤더를 찾을 수 없습니다: $TclapDirectory"
}
$parent = New-Item -ItemType Directory -Force (Split-Path $TclapDirectory)
$temp = Join-Path $parent.FullName ("tclap-stage-" + [guid]::NewGuid())
Invoke-BuildTool $git.Source @('-c','advice.detachedHead=false','clone','--depth','1','--branch','v1.2.4',
    'https://github.com/mirror/tclap.git',$temp) $log
$revision = & $git.Source -C $temp rev-parse HEAD
if ($LASTEXITCODE -ne 0 -or $revision -ne $TclapRevision -or
    !(Test-Files $temp @('include\tclap\CmdLine.h','COPYING'))) {
    throw "TCLAP 커밋 또는 파일 검증 실패. 점검할 폴더: $temp"
}
# A concurrent install cannot overwrite the destination.
[IO.Directory]::Move($temp, $TclapDirectory)
Write-BuildLog $log "설치 완료: $TclapDirectory"
