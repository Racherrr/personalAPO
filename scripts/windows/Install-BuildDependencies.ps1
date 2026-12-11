#Requires -Version 5.1
[CmdletBinding(SupportsShouldProcess, ConfirmImpact='High')]
param(
    [switch]$Approved,
    [ValidateSet('Original','Benchmark','Installer','Manager','RecoveryHelper','UI','DeviceSelector')][string]$Target = 'Original',
    [switch]$IncludeBenchmark,
    [switch]$IncludeInstaller,
    [string]$NsisPluginPins,
    [string]$NsisInstallerPath,
    [ValidatePattern('^10\.0\.\d+\.\d+$')][string]$SdkVersion = '10.0.26100.0'
)
$ErrorActionPreference = 'Stop'
# Windows PowerShell 5.1 uses the .NET Framework legacy path handling by default.
[AppContext]::SetSwitch('Switch.System.IO.UseLegacyPathHandling', $false)
[AppContext]::SetSwitch('Switch.System.IO.BlockLongPaths', $false)
. "$PSScriptRoot\BuildEnvironment.ps1"
. "$PSScriptRoot\DependencyInstall.ps1"
Assert-Windows
if ($IncludeInstaller) {
    if ($Target -notin 'Original','Installer') { throw '-IncludeInstaller requires the Original or Installer target.' }
    $Target = 'Installer'
}
if ($IncludeBenchmark -and $Target -notin 'Original','Benchmark','Installer') {
    throw '-IncludeBenchmark requires the Original, Benchmark or Installer target.'
}
if (($NsisInstallerPath -or $NsisPluginPins) -and $Target -ne 'Installer') {
    throw '-NsisInstallerPath와 -NsisPluginPins는 -IncludeInstaller와 함께 사용하십시오.'
}
$manifest = Import-PowerShellDataFile (Join-Path $PSScriptRoot 'DependencySources.psd1')
$config = Get-BuildEnvironment $target '' '' $SdkVersion
$checks = $config.Checks
if ($IncludeBenchmark -and $Target -eq 'Original') {
    $checks += [pscustomobject]@{Id='tclap'; Name='TCLAP 1.2.4'; Path=(Get-TclapHeader); Mode='승인 후 자동'}
}
$missing = @($checks | Where-Object { !$_.Path } | ForEach-Object { $_.Id })
foreach ($check in $checks) {
    if ($check.Path) { Write-Host "[재사용] $($check.Name): $($check.Path)" }
    else { Write-Host "[준비 필요] $($check.Name) — $($check.Mode)" }
}
$git = Get-Command git.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
if ($git) { Write-Host "[재사용] Git for Windows: $($git.Source)" }
elseif ($missing | Where-Object { $_ -in 'sndfile','fftw','muparserx','tclap' }) {
    Write-Host '[준비 필요] Git for Windows — 수동'
}
if ($config.NativePaths.Count -gt 0) {
    Write-Host '의존성을 준비할 때 libsndfile 및 FFTW를 원본 배포 DLL과 시험 링크합니다.'
}
Write-Host 'VS Build Tools 및 선택 NSIS 설치에는 UAC 승인이 필요합니다.'
if ($WhatIfPreference -or !$Approved) {
    Write-Host '설치 계획입니다. 동의하면 같은 옵션에 -Approved를 추가하십시오.'
    return
}
if (!$PSCmdlet.ShouldProcess($DependencyRoot, '개발 의존성 설치 및 링크 확인')) { return }
if (!$config.Sdk) { throw "Windows SDK $SdkVersion ($Target) 을 먼저 준비하십시오." }
if (!$git -and ($missing | Where-Object { $_ -in 'sndfile','fftw','muparserx','tclap' })) {
    throw 'Git for Windows가 필요합니다. https://git-scm.com/download/win'
}

$null = New-Item -ItemType Directory -Force -Path $DependencyRoot
if ([IO.File]::GetAttributes($DependencyRoot) -band [IO.FileAttributes]::ReparsePoint) {
    throw "The dependency directory must be a regular directory: $DependencyRoot"
}
$lock = [IO.File]::Open((Join-Path $DependencyRoot 'install.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
$stage = Join-Path $DependencyRoot ("stage-" + [guid]::NewGuid())
$before = [Environment]::GetEnvironmentVariables('Process')
try {
    $log = New-BuildLog 'install'
    $rebootMarker = Join-Path $DependencyRoot 'restart-required.txt'
    if ('vs' -in $missing -or 'nsis' -in $missing -or (Test-Path -LiteralPath $rebootMarker)) {
        $boot = (Get-CimInstance -ClassName Win32_OperatingSystem).LastBootUpTime.ToUniversalTime().ToString('o')
        if (Test-Path -LiteralPath $rebootMarker) {
            if ((Get-Content -LiteralPath $rebootMarker -Raw).Trim() -eq $boot) {
                Write-BuildLog $log 'Windows 재부팅 후 같은 -Approved 명령을 다시 실행하십시오.'
                exit 3010
            }
            Remove-Item -LiteralPath $rebootMarker
        }
    }

    foreach ($abandoned in Get-ChildItem -LiteralPath $DependencyRoot -Directory -Force -Filter 'stage-*') {
        if ($abandoned.Name -notmatch '^stage-[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}$') { continue }
        try { Remove-DependencyStage $DependencyRoot $abandoned.FullName }
        catch { Write-Warning "Could not remove abandoned stage $($abandoned.FullName): $_" }
    }
    if (!$missing) {
        Write-BuildLog $log "Existing dependencies are ready: $Target"
        return
    }

    $null = New-Item -ItemType Directory -Path $stage
    $cache = (New-Item -ItemType Directory -Force -Path (Join-Path $DependencyRoot 'downloads')).FullName
    if ('vs' -in $missing) {
        $status = Install-VisualStudioBuildTools
        if ($status -in 3010,1641) {
            Set-Content -LiteralPath $rebootMarker -Value $boot -Encoding Ascii
            Write-BuildLog $log 'Windows 재부팅 후 같은 -Approved 명령을 다시 실행하십시오.'
            exit 3010
        }
        if ($status -ne 0) { throw "Build Tools 설치 실패 ($status). Windows TEMP의 dd_setup 로그를 확인하십시오." }
        $config = Get-BuildEnvironment $target '' '' $SdkVersion
        if ($config.Checks | Where-Object { $_.Id -in 'vs','sdk' -and !$_.Path }) {
            throw '설치 후 VS 2022 도구 또는 요청한 Windows SDK를 탐지하지 못했습니다.'
        }
    }

    Import-VisualStudioEnvironment $config $log
    foreach ($name in 'CL','_CL_','LINK','_LINK_') { [Environment]::SetEnvironmentVariable($name,$null,'Process') }
    foreach ($dependency in $NativeDependencies) {
        if (!$config.NativePaths -or !$config.NativePaths.ContainsKey($dependency.Id)) { continue }
        if ($dependency.Id -eq 'muparserx') {
            if ($dependency.Id -in $missing) { Install-MuParserX $dependency }
        } elseif ($dependency.Id -in $missing) {
            Install-ImportLibrary $dependency $manifest.Sources[$dependency.Id]
        } else {
            Confirm-ImportLibrary $dependency $manifest.Sources[$dependency.Id] $config.NativePaths[$dependency.Id]
        }
    }

    if ('tclap' -in $missing) {
        $checkout = Join-Path $stage 'tclap'
        Get-PinnedSource $manifest.Sources.tclap $checkout
        Publish-Dependency $checkout (Split-Path $TclapDirectory -Leaf) @('include\tclap\CmdLine.h','COPYING')
    }
    Install-QtBuildTools

    if ('nsis' -in $missing) {
        try {
            $setup = Get-VerifiedFile $manifest.NSIS.Urls $manifest.NSIS.Sha256 $NsisInstallerPath
        } catch {
            Write-InstallerDependencyHelp $config $log
            throw
        }
        Write-BuildLog $log "NSIS $($manifest.NSIS.Version) 설치: $setup /S"
        $process = Start-Process -FilePath $setup -ArgumentList '/S' -Wait -PassThru -Verb RunAs
        if ($process.ExitCode -in 3010,1641) {
            Set-Content -LiteralPath $rebootMarker -Value $boot -Encoding Ascii
            Write-BuildLog $log 'Windows 재부팅 후 같은 -Approved 명령을 다시 실행하십시오.'
            exit 3010
        }
        if ($process.ExitCode -ne 0) { throw "NSIS 설치 실패 ($($process.ExitCode))." }
    }

    if ($Target -eq 'Installer') {
        $installerConfig = Get-BuildEnvironment 'Installer' '' '' $SdkVersion
        $pins = if ($NsisPluginPins) { Get-Content -LiteralPath $NsisPluginPins -Raw | ConvertFrom-Json }
        $pinDirectory = if ($NsisPluginPins) { Split-Path -Parent (Resolve-Path -LiteralPath $NsisPluginPins).Path }
        foreach ($check in ($installerConfig.Checks | Where-Object { $_.Id -in $NsisPluginNames -and !$_.Path })) {
            $pin = if ($pins) { $pins.($check.Id) }
            if ($pin) {
                $localArchive = $pin.archivePath
                if ($localArchive -and ![IO.Path]::IsPathRooted($localArchive)) {
                    $localArchive = Join-Path $pinDirectory $localArchive
                }
                Install-NsisPlugin $check.Id $pin $localArchive
            }
            else { Write-BuildLog $log "$($check.Id): 검증된 ZIP 고정값이 없습니다. 문서의 수동 절차를 따르십시오." }
        }
    }

    $powershell = (Get-Process -Id $PID).Path
    $targets = @($Target)
    if ($IncludeBenchmark -and $Target -eq 'Original') { $targets += 'Benchmark' }
    foreach ($checkTarget in $targets) {
        Invoke-BuildTool $powershell @('-NoProfile','-File',"$PSScriptRoot\Test-BuildEnvironment.ps1",
            '-Target',$checkTarget,'-SdkVersion',$SdkVersion) $log
    }
} catch {
    Write-BuildLog $log "[실패] $($_.Exception.Message)"
    throw
} finally {
    foreach ($key in [Environment]::GetEnvironmentVariables('Process').Keys) {
        if (!$before.ContainsKey($key)) { [Environment]::SetEnvironmentVariable($key,$null,'Process') }
    }
    foreach ($key in $before.Keys) { [Environment]::SetEnvironmentVariable($key,$before[$key],'Process') }
    try {
        if (Test-Path -LiteralPath $stage) {
            try { Remove-DependencyStage $DependencyRoot $stage }
            catch { Write-Warning "Could not remove staging directory $stage : $_" }
        }
    } finally { $lock.Dispose() }
}
