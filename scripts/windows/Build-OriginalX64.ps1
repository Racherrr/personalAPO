#Requires -Version 5.1
param(
    [ValidateSet('Original','Benchmark','Installer','Manager','RecoveryHelper','UI','DeviceSelector')][string]$Target = 'Original',
    [switch]$CompileOnly,
    [string]$QtRoot,
    [string]$QtMsBuild,
    [ValidatePattern('^10\.0\.\d+\.\d+$')][string]$SdkVersion
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\BuildEnvironment.ps1"
Assert-Windows
if ($CompileOnly -and $Target -ne 'UI') { throw '-CompileOnly is available for the UI target.' }
$log = New-BuildLog "build-$Target"
$config = Get-BuildEnvironment $Target $QtRoot $QtMsBuild $SdkVersion
Write-EnvironmentReport $config $log
if ($config.Checks | Where-Object { !$_.Path -and (!$CompileOnly -or $_.Id -ne 'deployqt') }) {
    if ($Target -eq 'Installer') { Write-InstallerDependencyHelp $config $log }
    throw "빌드 의존성이 누락되었습니다. Install-BuildDependencies.ps1 -Approved를 실행하십시오. 로그: $log"
}

$before = [Environment]::GetEnvironmentVariables('Process')
Push-Location $PersonalApoRoot
try {
    Import-VisualStudioEnvironment $config $log
    if ($Target -in 'Manager','RecoveryHelper') {
        $outputName = if ($Target -eq 'Manager') { 'personalAPO.exe' } else { 'PersonalApoRecovery.exe' }
        Invoke-BuildTool $config.MSBuild @("Manager\$Target.vcxproj",'/m','/nr:false','/p:Configuration=Release',
            '/p:Platform=x64',"/p:WindowsTargetPlatformVersion=$($config.Sdk)","/p:VCToolsVersion=$($config.Toolset)") $log
        if (!(Test-Files 'x64\Release' @($outputName))) { throw "$Target x64 산출물이 없습니다." }
        Write-BuildLog $log "빌드 명령 완료: $Target / Release / x64"
        return
    }
    if ($Target -eq 'UI') {
        Invoke-BuildTool $config.MSBuild @('Manager\Manager.vcxproj','/m','/nr:false','/p:Configuration=Release',
            '/p:Platform=x64',"/p:WindowsTargetPlatformVersion=$($config.Sdk)","/p:VCToolsVersion=$($config.Toolset)") $log
        if (!(Test-Files 'x64\Release' @('personalAPO.exe'))) { throw 'Manager build output is missing.' }
        $manager = Join-Path $PersonalApoRoot 'x64\Release\personalAPO.exe'
        $qtBin = Join-Path $config.Qt 'bin'
        $env:PATH = "$qtBin;$env:PATH"
        $directory = New-Item -ItemType Directory -Force 'build-PersonalApoEditor'
        Push-Location $directory.FullName
        try {
            Invoke-BuildTool (Join-Path $qtBin 'qmake.exe') @(
                (Join-Path $PersonalApoRoot 'PersonalUI\PersonalUI.pro'), 'CONFIG+=release') $log
            Invoke-BuildTool $config.Jom @() $log
            if (!(Test-Files 'release' @('PersonalApoUI.exe'))) { throw 'UI x64 산출물이 없습니다.' }
            if ($CompileOnly) {
                Write-BuildLog $log 'Build complete: UI / Release / x64 (compile only)'
                return
            }
            $destination = New-Item -ItemType Directory -Force (Join-Path $PersonalApoRoot 'x64\Release')
            $appDirectory = Join-Path $destination.FullName 'personalAPO-app'
            foreach ($name in 'personalAPO.exe','PersonalApoUI.exe') {
                $published = Join-Path $appDirectory $name
                if (!(Test-Path -LiteralPath $published -PathType Leaf)) { continue }
                try {
                    $file = [IO.File]::Open($published, 'Open', 'ReadWrite', 'None')
                    $file.Dispose()
                } catch [IO.IOException], [UnauthorizedAccessException] {
                    throw "UI compiled. Close the staged application before deployment or use -CompileOnly. $published"
                }
            }
            $stage = New-Item -ItemType Directory -Path (Join-Path $destination.FullName ("personalAPO-stage-" + [guid]::NewGuid().ToString('N')))
            try {
                $appFile = Join-Path $stage.FullName 'PersonalApoUI.exe'
                Copy-Item -LiteralPath 'release\PersonalApoUI.exe' -Destination $appFile
                Copy-Item -LiteralPath $manager -Destination (Join-Path $stage.FullName 'personalAPO.exe')
                Invoke-BuildTool (Join-Path $qtBin 'windeployqt.exe') @('--release','--no-translations','--no-compiler-runtime',
                    $appFile) $log
                if (!(Test-Files $stage.FullName @('personalAPO.exe','PersonalApoUI.exe','Qt6Core.dll','platforms\qwindows.dll'))) {
                    throw 'Application deployment is incomplete.'
                }
                $previous = "$($stage.FullName)-previous"
                if (Test-Path -LiteralPath $appDirectory) { Move-Item -LiteralPath $appDirectory -Destination $previous }
                try { Move-Item -LiteralPath $stage.FullName -Destination $appDirectory }
                catch {
                    if (Test-Path -LiteralPath $previous) { Move-Item -LiteralPath $previous -Destination $appDirectory }
                    throw
                }
                if (Test-Path -LiteralPath $previous) {
                    try { Remove-Item -LiteralPath $previous -Recurse -Force }
                    catch { Write-Warning "Deployment succeeded. Could not fully remove $previous : $_" }
                }
            } finally {
                if (Test-Path -LiteralPath $stage.FullName) { Remove-Item -LiteralPath $stage.FullName -Recurse -Force }
            }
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
        $projects = 'EqualizerAPO;DeviceSelector;VoicemeeterClient'
        if ($Target -eq 'Installer') { $projects += ';Benchmark' }
        Invoke-BuildTool $config.MSBuild ($arguments + @("/t:$projects",
            "/p:QtMsBuild=$($config.QtMsBuild)", "/p:QtInstall=$($config.Qt)")) $log

        $outputs = @('EqualizerAPO.dll','DeviceSelector.exe','VoicemeeterClient.exe')
        if ($Target -eq 'Installer') { $outputs += 'Benchmark.exe' }
        if (!(Test-Files 'x64\Release' $outputs)) { throw 'x64\Release에 원본 빌드 산출물이 누락되었습니다.' }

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
