#Requires -Version 5.1
param(
    [ValidateSet('Original','Benchmark','Installer','Manager','RecoveryHelper','UI','DeviceSelector')][string]$Target = 'Original',
    [string]$QtRoot,
    [string]$QtMsBuild,
    [ValidatePattern('^10\.0\.\d+\.\d+$')][string]$SdkVersion
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\BuildEnvironment.ps1"
Assert-Windows
$log = New-BuildLog "check-$Target"
$config = Get-BuildEnvironment $Target $QtRoot $QtMsBuild $SdkVersion
Write-EnvironmentReport $config $log
if ($config.Checks | Where-Object { !$_.Path }) {
    if ($Target -eq 'Installer') { Write-InstallerDependencyHelp $config $log }
    exit 1
}
Write-BuildLog $log '파일 및 도구 탐지 통과. 컴파일과 링크는 빌드에서 확인합니다.'
