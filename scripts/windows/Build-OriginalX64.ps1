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
$log = New-BuildLog "build-$Target"
$config = Get-BuildEnvironment $Target $QtRoot $QtMsBuild $SdkVersion
Write-EnvironmentReport $config $log
if ($config.Checks | Where-Object { !$_.Path }) {
    if ($Target -eq 'Installer') { Write-InstallerDependencyHelp $config $log }
    throw "빌드 의존성이 누락되었습니다. Install-BuildDependencies.ps1 -Approved를 실행하십시오. 로그: $log"
}

$before = [Environment]::GetEnvironmentVariables('Process')
Push-Location $PersonalApoRoot
try {
    Import-VisualStudioEnvironment $config $log
    if ($Target -in 'Manager','RecoveryHelper') {
        $outputName = if ($Target -eq 'Manager') { 'PersonalApoManager.exe' } else { 'PersonalApoRecovery.exe' }
        Invoke-BuildTool $config.MSBuild @("Manager\$Target.vcxproj",'/m','/nr:false','/p:Configuration=Release',
            '/p:Platform=x64',"/p:WindowsTargetPlatformVersion=$($config.Sdk)","/p:VCToolsVersion=$($config.Toolset)") $log
        if (!(Test-Files 'x64\Release' @($outputName))) { throw "$Target x64 산출물이 없습니다." }
        Write-BuildLog $log "빌드 명령 완료: $Target / Release / x64"
        return
    }
    if ($Target -eq 'UI') {
        $qtBin = Join-Path $config.Qt 'bin'
        $env:PATH = "$qtBin;$env:PATH"
        $directory = New-Item -ItemType Directory -Force 'build-PersonalApoUI'
        Push-Location $directory.FullName
        try {
            Invoke-BuildTool (Join-Path $qtBin 'qmake.exe') @(
                (Join-Path $PersonalApoRoot 'PersonalUI\PersonalUI.pro'), 'CONFIG+=release') $log
            Invoke-BuildTool $config.Jom @() $log
            if (!(Test-Files 'release' @('personalAPO.exe'))) { throw 'UI x64 산출물이 없습니다.' }
            $destination = New-Item -ItemType Directory -Force (Join-Path $PersonalApoRoot 'x64\Release')
            $appDirectory = New-Item -ItemType Directory -Force (Join-Path $destination.FullName 'personalAPO-app')
            $appFile = Join-Path $appDirectory.FullName 'personalAPO.exe'
            Copy-Item -LiteralPath 'release\personalAPO.exe' -Destination $appFile -Force
            Invoke-BuildTool (Join-Path $qtBin 'windeployqt.exe') @('--release','--no-translations','--no-compiler-runtime',
                $appFile) $log
        } finally { Pop-Location }
        Write-BuildLog $log '빌드 명령 완료: UI / Release / x64'
        return
    }
    foreach ($dependency in $NativeDependencies) {
        $path = $config.NativePaths[$dependency.Id]
        $headers = Join-Path $path $dependency.Headers
        $libraries = Join-Path $path $dependency.Libraries
        # CL and LINK prepend these options for MSBuild and qmake/JOM.
        $env:CL = ('/I"{0}" {1}' -f $headers, $env:CL)
        $env:LINK = ('/LIBPATH:"{0}" {1}' -f $libraries, $env:LINK)
    }
    $arguments = @('EqualizerAPO.sln','/m','/nr:false','/p:Configuration=Release','/p:Platform=x64',
        "/p:WindowsTargetPlatformVersion=$($config.Sdk)", "/p:VCToolsVersion=$($config.Toolset)")
    if ($config.TclapHeader) {
        $tclapInclude = Split-Path (Split-Path $config.TclapHeader)
        $env:INCLUDE = "$tclapInclude;$env:INCLUDE"
    }

    if ($Target -eq 'Benchmark') {
        Invoke-BuildTool $config.MSBuild ($arguments + '/t:Benchmark') $log
        if (!(Test-Files 'x64\Release' @('Benchmark.exe'))) { throw 'Benchmark.exe 산출물이 없습니다.' }
    } else {
        $env:PATH = "$(Join-Path $config.Qt 'bin');$env:PATH"
        if ($Target -eq 'DeviceSelector') {
            Invoke-BuildTool $config.MSBuild ($arguments + @('/t:DeviceSelector',
                "/p:QtMsBuild=$($config.QtMsBuild)", "/p:QtInstall=$($config.Qt)")) $log
            if (!(Test-Files 'x64\Release' @('DeviceSelector.exe'))) { throw 'DeviceSelector.exe is missing.' }
            Write-BuildLog $log '빌드 명령 완료: DeviceSelector / Release / x64'
            return
        }
        $projects = 'EqualizerAPO;DeviceSelector;VoicemeeterClient;UpdateChecker'
        if ($Target -eq 'Installer') { $projects += ';Benchmark' }
        Invoke-BuildTool $config.MSBuild ($arguments + @("/t:$projects",
            "/p:QtMsBuild=$($config.QtMsBuild)", "/p:QtInstall=$($config.Qt)")) $log

        $outputs = @('EqualizerAPO.dll','DeviceSelector.exe','VoicemeeterClient.exe','UpdateChecker.exe')
        if ($Target -eq 'Installer') { $outputs += 'Benchmark.exe' }
        if (!(Test-Files 'x64\Release' $outputs)) { throw 'x64\Release에 원본 빌드 산출물이 누락되었습니다.' }

        $editorDir = New-Item -ItemType Directory -Force 'build-Editor-Desktop_Qt_6_7_2_MSVC2022_64bit'
        Push-Location $editorDir.FullName
        try {
            Invoke-BuildTool (Join-Path $config.Qt 'bin\qmake.exe') @(
                (Join-Path $PersonalApoRoot 'Editor\Editor.pro'),'-r','CONFIG+=release','CONFIG+=c++17') $log
            Invoke-BuildTool $config.Jom @() $log
            if (!(Test-Files 'release' @('Editor.exe'))) { throw 'Editor.exe 산출물이 없습니다.' }
        } finally { Pop-Location }

        if ($Target -eq 'Installer') {
            Push-Location Setup
            try {
                $nsisArgs = @('/V4')
                if ($config.Checks | Where-Object { $_.Id -in $NsisPluginNames -and $_.Path.StartsWith("$NsisPluginRoot\") }) {
                    $nsisArgs += ('/X!addplugindir /x86-ansi "{0}"' -f (Join-Path $NsisPluginRoot 'Plugins\x86-ansi'))
                    if (Test-Path -LiteralPath (Join-Path $NsisPluginRoot 'Include') -PathType Container) {
                        $nsisArgs += ('/X!addincludedir "{0}"' -f (Join-Path $NsisPluginRoot 'Include'))
                    }
                }
                Invoke-BuildTool $config.Nsis ($nsisArgs + 'Setup64.nsi') $log
                if (!(Test-Files '.' @('EqualizerAPO-x64-1.4.2.exe'))) { throw '원본 x64 설치 프로그램 산출물이 없습니다.' }
            } finally { Pop-Location }
        }
    }
    Write-BuildLog $log "빌드 명령 완료: $Target / Release / x64"
} catch {
    Write-BuildLog $log "[실패] $($_.Exception.Message)"
    throw
} finally {
    Pop-Location
    foreach ($key in [Environment]::GetEnvironmentVariables('Process').Keys) {
        if (!$before.ContainsKey($key)) { [Environment]::SetEnvironmentVariable($key, $null, 'Process') }
    }
    foreach ($key in $before.Keys) {
        [Environment]::SetEnvironmentVariable($key, $before[$key], 'Process')
    }
}
