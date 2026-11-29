$PersonalApoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$DependencyRoot = Join-Path $PersonalApoRoot 'build-windows-deps'
$TclapDirectory = Join-Path $DependencyRoot 'tclap-1.2.4'
$NativeDependencies = @(
    @{ Id='sndfile'; Name='libsndfile x64 (자동 준비 버전 1.2.2)'; Directory='libsndfile'; Legacy='libsndfile'
       Files=@('include\sndfile.h','lib\sndfile.lib','include\sndfile.hh'); Headers='include'; Libraries='lib' }
    @{ Id='fftw'; Name='FFTW 3 단정밀도 x64 (자동 준비 헤더 3.3.10)'; Directory='fftw'; Legacy='fftw'
       Files=@('include\fftw3.h','lib\fftw3f.lib'); Headers='include'; Libraries='lib' }
    @{ Id='muparserx'; Name='muParserX 3.0.1 x64 Release (C++17)'
       Files=@('parser\mpParser.h','lib64\muparserx.lib'); Headers='parser'; Libraries='lib64' }
)

function Get-MuParserDirectory($Toolset) {
    # Advance the recipe suffix when changing the patch or ABI-relevant options.
    if ($Toolset) { "muparserx-3.0.1-cpp17-r1-$Toolset" }
}

$NsisPluginRoot = Join-Path $DependencyRoot 'nsis-plugins'
$NsisPluginNames = @('NSISpcre','AccessControl','nsArray')

function Test-NsisX86Dll($Path) {
    if (!$Path -or !(Test-Path -LiteralPath $Path -PathType Leaf)) { return $false }
    $reader = [IO.BinaryReader]::new([IO.File]::OpenRead($Path))
    try {
        if ($reader.BaseStream.Length -lt 64 -or $reader.ReadUInt16() -ne 0x5A4D) { return $false }
        $reader.BaseStream.Position = 60
        $offset = $reader.ReadUInt32()
        if ($offset -lt 64 -or ($offset + 26L) -gt $reader.BaseStream.Length) { return $false }
        $reader.BaseStream.Position = $offset
        if ($reader.ReadUInt32() -ne 0x4550 -or $reader.ReadUInt16() -ne 0x14c) { return $false }
        $reader.BaseStream.Position = $offset + 22
        return (($reader.ReadUInt16() -band 0x2000) -ne 0) -and ($reader.ReadUInt16() -eq 0x10b)
    } finally { $reader.Dispose() }
}

function Assert-Windows {
    if ($env:OS -ne 'Windows_NT' -or $env:PROCESSOR_ARCHITECTURE -ne 'AMD64') {
        throw 'Windows x64의 64비트 PowerShell에서 실행하십시오.'
    }
}

function Find-File($Paths) {
    foreach ($item in $Paths) {
        if ($item -and (Test-Path -LiteralPath $item -PathType Leaf)) {
            return (Resolve-Path -LiteralPath $item).Path
        }
    }
}

function Test-Files($Directory, $Files) {
    if (!$Directory) { return $false }
    foreach ($file in $Files) {
        if (!(Test-Path -LiteralPath (Join-Path $Directory $file) -PathType Leaf)) { return $false }
    }
    return $true
}

function New-BuildLog($Name) {
    $directory = New-Item -ItemType Directory -Force (Join-Path $PersonalApoRoot 'build-windows-logs')
    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss-fff'
    $log = Join-Path $directory.FullName "$Name-$stamp-$PID.log"
    Write-Host "로그: $log"
    return $log
}

function Write-BuildLog($Log, $Message) {
    [IO.File]::AppendAllText($Log, "$Message$([Environment]::NewLine)", [Text.UTF8Encoding]::new($false))
    Write-Host $Message
}

function ConvertTo-NativeArgument([string]$Value) {
    if ($Value -and $Value -notmatch '[\s"]') { return $Value }
    '"' + (($Value -replace '(\\*)"', '$1$1\"') -replace '(\\+)$', '$1$1') + '"'
}

function ConvertFrom-ToolOutput([byte[]]$Bytes, [Text.Encoding]$Fallback, [switch]$Utf16) {
    if ($Utf16 -or ($Bytes.Length -ge 2 -and $Bytes[0] -eq 255 -and $Bytes[1] -eq 254)) {
        return [Text.Encoding]::Unicode.GetString($Bytes).TrimStart([char]0xFEFF)
    }
    try {
        return [Text.UTF8Encoding]::new($false, $true).GetString($Bytes).TrimStart([char]0xFEFF)
    } catch {
        return $Fallback.GetString($Bytes)
    }
}

function Invoke-NativeCapture($Exe, [string]$CommandLine, [switch]$CmdUnicode) {
    $info = [Diagnostics.ProcessStartInfo]::new()
    $info.FileName = $Exe
    $info.Arguments = $CommandLine
    $info.WorkingDirectory = (Get-Location).ProviderPath
    $info.UseShellExecute = $false
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    # Keep diagnostic language settings in this process tree only.
    $info.EnvironmentVariables['VSLANG'] = '1033'
    $info.EnvironmentVariables['DOTNET_CLI_UI_LANGUAGE'] = 'en-US'
    $fallback = [Text.Encoding]::UTF8
    if ($env:OS -eq 'Windows_NT') {
        $pages = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Nls\CodePage'
        $codePage = if ($CmdUnicode -or [IO.Path]::GetFileName($Exe) -in 'MSBuild.exe','powershell.exe') { $pages.OEMCP } else { $pages.ACP }
        $fallback = [Text.Encoding]::GetEncoding([int]$codePage)
    }
    $process = [Diagnostics.Process]::new()
    $process.StartInfo = $info
    $stdout = [IO.MemoryStream]::new()
    $stderr = [IO.MemoryStream]::new()
    try {
        $null = $process.Start()
        $outTask = $process.StandardOutput.BaseStream.CopyToAsync($stdout)
        $errTask = $process.StandardError.BaseStream.CopyToAsync($stderr)
        $process.WaitForExit()
        $outTask.GetAwaiter().GetResult()
        $errTask.GetAwaiter().GetResult()
        $errorBytes = $stderr.ToArray()
        # cmd /u applies to built-in commands. Other processes may emit OEM stderr.
        $unicodeError = $CmdUnicode -and ($errorBytes -contains [byte]0)
        [pscustomobject]@{
            ExitCode = $process.ExitCode
            StdOut = ConvertFrom-ToolOutput ($stdout.ToArray()) $fallback -Utf16:$CmdUnicode
            StdErr = ConvertFrom-ToolOutput $errorBytes $fallback -Utf16:$unicodeError
        }
    } finally {
        $process.Dispose()
        $stdout.Dispose()
        $stderr.Dispose()
    }
}

function Invoke-BuildTool($Exe, [string[]]$Arguments, $Log) {
    $commandLine = ($Arguments | ForEach-Object { ConvertTo-NativeArgument $_ }) -join ' '
    Write-BuildLog $Log "$Exe $commandLine"
    $result = Invoke-NativeCapture $Exe $commandLine
    foreach ($output in $result.StdOut,$result.StdErr) {
        if ($output) { Write-BuildLog $Log ($output.TrimEnd([char[]]@(13,10))) }
    }
    Write-BuildLog $Log "종료 코드: $($result.ExitCode)"
    if ($result.ExitCode -ne 0) {
        throw "명령 실패 (종료 코드 $($result.ExitCode)). 로그: $Log"
    }
}

function Test-QtLinguistTool($Directory, $Name) {
    if (!$Directory) { return [pscustomobject]@{ Path=$null; Detail='Qt bin 디렉터리 없음' } }
    $path = Join-Path $Directory "$Name.exe"
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) {
        return [pscustomobject]@{ Path=$null; Detail="파일 없음: $path" }
    }
    try {
        $result = Invoke-NativeCapture $path '-version'
        $output = "$($result.StdOut) $($result.StdErr)".Trim()
        if ($result.ExitCode -eq 0 -and $output -match '\b6\.7\.2\b') {
            return [pscustomobject]@{ Path=$path; Detail=$output }
        }
        return [pscustomobject]@{ Path=$null; Detail="$path | 종료 코드 $($result.ExitCode) | $output" }
    } catch {
        return [pscustomobject]@{ Path=$null; Detail="$path | $($_.Exception.Message)" }
    }
}

function Get-TclapHeader {
    Find-File @('C:\Program Files\tclap-1.2.4\include\tclap\CmdLine.h',
        "$TclapDirectory\include\tclap\CmdLine.h")
}

function Get-BuildEnvironment([string]$Target, [string]$QtRoot, [string]$QtMsBuild, [string]$SdkVersion) {
    Assert-Windows
    $programFiles86 = [Environment]::GetEnvironmentVariable('ProgramFiles(x86)')
    $vswhere = Find-File @("$programFiles86\Microsoft Visual Studio\Installer\vswhere.exe",
        (Get-Command vswhere.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source)
    $devCmd = $null
    $msbuild = $null
    $toolset = $null
    if ($vswhere) {
        $vsArgs = @('-latest','-products','*','-version','[17.0,18.0)','-requires','Microsoft.Component.MSBuild',
            'Microsoft.VisualStudio.Component.VC.Tools.x86.x64')
        if ($Target -notin 'Manager','RecoveryHelper','UI') { $vsArgs += 'Microsoft.VisualStudio.Component.VC.ATL' }
        $vsArgs += @('-property','installationPath')
        $vs = & $vswhere @vsArgs | Select-Object -First 1
        if ($vs) {
            $devCmd = Find-File @("$vs\Common7\Tools\VsDevCmd.bat")
            $msbuild = Find-File @("$vs\MSBuild\Current\Bin\amd64\MSBuild.exe")
            $toolset = Get-ChildItem -LiteralPath "$vs\VC\Tools\MSVC" -Directory -ErrorAction SilentlyContinue |
                Where-Object { $_.Name -match '^14\.(3[0-9]|4[0-9])\.' -and
                    (Test-Files $_.FullName @('bin\Hostx64\x64\cl.exe','bin\Hostx64\x64\link.exe')) -and
                    ($Target -in 'Manager','RecoveryHelper','UI' -or (Test-Files $_.FullName @('atlmfc\lib\x64\atls.lib'))) } |
                Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
        }
    }
    $kits = (Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\Microsoft\Windows Kits\Installed Roots' -Name KitsRoot10 -ErrorAction SilentlyContinue).KitsRoot10
    if (!$kits) { $kits = "$programFiles86\Windows Kits\10" }
    $sdkHeaders = @('um\Windows.h','ucrt\stdio.h')
    $sdkLibraries = @('ucrt\x64\ucrt.lib')
    if ($Target -in 'Manager','RecoveryHelper','UI') {
        $sdkHeaders += @('um\mmdeviceapi.h','winrt\wrl\client.h')
        $sdkLibraries += @('um\x64\Ole32.Lib','um\x64\Shell32.Lib','um\x64\AdvAPI32.Lib','um\x64\User32.Lib')
    } else {
        $sdkHeaders += @('um\audioenginebaseapo.h','um\BaseAudioProcessingObject.h')
        $sdkLibraries += @('um\x64\AudioBaseProcessingObject.lib','um\x64\audiomediatypecrt.lib',
            'um\x64\audioeng.lib','um\x64\wmcodecdspuuid.lib')
    }
    if ($Target -eq 'RecoveryHelper') {
        $sdkHeaders += 'um\ktmw32.h'
        $sdkLibraries += 'um\x64\KtmW32.Lib'
    }
    $sdk = Get-ChildItem -LiteralPath (Join-Path $kits 'Include') -Directory -ErrorAction SilentlyContinue |
        Where-Object {
            $version = $_.Name
            $version -match '^10\.0\.\d+\.\d+$' -and (!$SdkVersion -or $version -eq $SdkVersion) -and
            (Test-Files $_.FullName $sdkHeaders) -and
            (Test-Files (Join-Path $kits "Lib\$version") $sdkLibraries)
        } | Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1

    $tclap = $null
    $vsReady = $msbuild -and $devCmd -and $toolset
    $rows = @(
        [pscustomobject]@{ Id='vs'; Name='VS 2022 Build Tools / MSBuild / VsDevCmd / MSVC v143 x64'; Path=$(if ($vsReady) { "$msbuild | $($toolset.Name)" }); Mode='승인 후 자동 (관리자 권한)' }
        [pscustomobject]@{ Id='sdk'; Name="Windows SDK 10.0 x64 ($Target, 요청 버전: $SdkVersion)"; Path=$sdk.FullName; Mode='수동 (기존 SDK 재사용)' }
    )
    if ($Target -in 'Manager','RecoveryHelper') {
        return [pscustomobject]@{ Checks=$rows; DevCmd=$devCmd; MSBuild=$msbuild; Toolset=$toolset.Name; Sdk=$sdk.Name }
    }
    $nativePaths = @{}
    if ($Target -ne 'UI') {
        foreach ($dependency in $NativeDependencies) {
            if ($dependency.Id -eq 'muparserx') {
                $directory = Get-MuParserDirectory $toolset.Name
                $local = if ($directory) { Join-Path $DependencyRoot $directory }
                $path = if (Test-Files $local $dependency.Files) { $local }
            } else {
                $local = Join-Path $DependencyRoot $dependency.Directory
                $legacy = Join-Path 'C:\Program Files' $dependency.Legacy
                $path = if (Test-Files $local $dependency.Files) { $local }
                        elseif (Test-Files $legacy $dependency.Files) { $legacy }
            }
            $nativePaths[$dependency.Id] = $path
            $rows += [pscustomobject]@{ Id=$dependency.Id; Name=$dependency.Name; Path=$path; Mode='승인 후 자동'; Expected=$local }
        }
    }
    if ($Target -in 'Benchmark','Installer') {
        $tclap = Get-TclapHeader
        $rows += [pscustomobject]@{ Id='tclap'; Name='TCLAP 1.2.4 헤더'; Path=$tclap; Mode='승인 후 자동 (Git 필요)' }
    }

    $qt = $null
    $jom = $null
    $qtIntegration = $null
    if ($Target -ne 'Benchmark') {
        $qmakeOnPath = Get-Command qmake.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
        $qtRoots = if ($QtRoot) { @($QtRoot) } else {
            @($env:QT_ROOT, $env:QTDIR, 'C:\Qt\6.7.2\msvc2022_64', 'C:\Qt\6.7.2\msvc2019_64',
                (Join-Path $DependencyRoot 'qt-6.7.2-msvc2022_64'), (Join-Path $DependencyRoot 'qt-6.7.2-msvc2019_64'),
                $(if ($qmakeOnPath) { Split-Path (Split-Path $qmakeOnPath.Source) }))
        }
        foreach ($candidate in $qtRoots) {
            if (!(Test-Files $candidate @('bin\qmake.exe','mkspecs\qconfig.pri',
                'lib\Qt6Core.lib','lib\Qt6Gui.lib','lib\Qt6Widgets.lib','lib\Qt6Network.lib'))) { continue }
            $version = & (Join-Path $candidate 'bin\qmake.exe') -query QT_VERSION
            if ($LASTEXITCODE -eq 0 -and $version -eq '6.7.2' -and
                (Select-String -LiteralPath (Join-Path $candidate 'mkspecs\qconfig.pri') -Pattern '^QT_ARCH\s*=\s*x86_64\s*$' -Quiet) -and
                (& (Join-Path $candidate 'bin\qmake.exe') -query QMAKE_XSPEC) -eq 'win32-msvc') {
                $qt = (Resolve-Path -LiteralPath $candidate).Path
                break
            }
        }
        $qtBin = if ($qt) { Join-Path $qt 'bin' }
        if ($Target -ne 'UI') {
            foreach ($tool in 'lrelease','lupdate') {
                $probe = Test-QtLinguistTool $qtBin $tool
                $rows += [pscustomobject]@{ Id=$tool; Name="Qt Linguist $tool 6.7.2"; Path=$probe.Path
                    Mode='승인 후 자동'; Expected=$probe.Detail }
            }
            $integrationPaths = if ($QtMsBuild) { @($QtMsBuild) } else {
                @($env:QtMsBuild, "$env:LOCALAPPDATA\QtMsBuild", (Join-Path $DependencyRoot 'qt-msbuild-3.3.1'),
                    (Join-Path $PersonalApoRoot 'DeviceSelector\QtMsBuild'),
                    (Join-Path $PersonalApoRoot 'UpdateChecker\QtMsBuild'))
            }
            foreach ($candidate in $integrationPaths) {
                if (Test-Files $candidate @('Qt.props','qt.targets','qt_defaults.props','qt_tasks.targets')) {
                    $qtIntegration = (Resolve-Path -LiteralPath $candidate).Path
                    break
                }
            }
        } else {
            $deploy = if ($qtBin) { Find-File @((Join-Path $qtBin 'windeployqt.exe')) }
            $rows += [pscustomobject]@{ Id='deployqt'; Name='windeployqt 6.7.2'; Path=$deploy; Mode='Qt 기본 도구' }
        }
        $jom = Find-File @($env:JOM_EXE, 'C:\Qt\Tools\QtCreator\bin\jom\jom.exe', (Join-Path $DependencyRoot 'jom-1.1.3\jom.exe'),
            (Get-Command jom.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source)
        $rows += @(
            [pscustomobject]@{ Id='qt'; Name='Qt 6.7.2 MSVC x64 (Core / Gui / Widgets / Network)'; Path=$qt; Mode='승인 후 자동' }
            [pscustomobject]@{ Id='jom'; Name='jom (자동 준비 버전 1.1.3)'; Path=$jom; Mode='승인 후 자동' }
        )
        if ($Target -ne 'UI') {
            $rows += [pscustomobject]@{ Id='qtmsbuild'; Name='Qt/MSBuild (Qt VS Tools의 빌드 통합 파일)'; Path=$qtIntegration; Mode='승인 후 자동' }
        }
    }

    $nsis = $null
    if ($Target -eq 'Installer') {
        $nsis = Find-File @($env:MAKENSIS_EXE, "$programFiles86\NSIS\makensis.exe",
            "$env:ProgramFiles\NSIS\makensis.exe",
            (Get-Command makensis.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source)
        $nsisRoot = if ($nsis) { Split-Path $nsis }
        $rows += [pscustomobject]@{ Id='nsis'; Name='NSIS makensis (자동 준비 버전 3.10)'; Path=$nsis; Mode='선택 자동 (관리자 권한)' }
        foreach ($plugin in $NsisPluginNames) {
            $pluginPath = $null
            $requiresHeader = $plugin -in 'NSISpcre','nsArray'
            foreach ($root in $nsisRoot,$NsisPluginRoot) {
                if (!$root) { continue }
                $dll = Join-Path $root "Plugins\x86-ansi\$plugin.dll"
                if ((Test-NsisX86Dll $dll) -and
                    (!$requiresHeader -or (Test-Files $root @("Include\$plugin.nsh")))) {
                    $pluginPath = $dll
                    break
                }
            }
            $rows += [pscustomobject]@{ Id=$plugin; Name="NSIS $plugin (x86 ANSI)"; Path=$pluginPath
                Mode='승인된 ZIP 버전·SHA-256 제공 시 자동 또는 수동'; Expected="Plugins\x86-ansi\$plugin.dll" }
        }
    }
    return [pscustomobject]@{
        Checks=$rows; NativePaths=$nativePaths; DevCmd=$devCmd; MSBuild=$msbuild; Toolset=$toolset.Name; Sdk=$sdk.Name
        Qt=$qt; QtMsBuild=$qtIntegration; Jom=$jom; TclapHeader=$tclap; Nsis=$nsis
    }
}

function Write-EnvironmentReport($Configuration, $Log) {
    foreach ($check in $Configuration.Checks) {
        if ($check.Path) {
            Write-BuildLog $Log "[발견] $($check.Name): $($check.Path)"
        } else {
            $expected = if ($check.Expected) { " | 예상 경로: $($check.Expected)" }
            Write-BuildLog $Log "[누락] $($check.Name) — $($check.Mode)$expected"
        }
    }
}

function Write-InstallerDependencyHelp($Configuration, $Log) {
    $missing = @($Configuration.Checks | Where-Object { !$_.Path } | ForEach-Object { $_.Id })
    if ('tclap' -in $missing -or 'nsis' -in $missing) {
        Write-BuildLog $Log '.\scripts\windows\Install-BuildDependencies.ps1 -Approved -IncludeInstaller'
    }
    if ('nsis' -in $missing) {
        Write-BuildLog $Log '다운로드가 차단되면 NSIS 3.10 공식 설치 파일을 브라우저로 받은 뒤 다음 명령을 실행하십시오.'
        Write-BuildLog $Log '.\scripts\windows\Install-BuildDependencies.ps1 -Approved -IncludeInstaller -NsisInstallerPath ".\nsis-3.10-setup.exe"'
    }
    if ($missing | Where-Object { $_ -in $NsisPluginNames }) {
        Write-BuildLog $Log '플러그인 ZIP의 검증된 SHA-256 및 ANSI 경로를 JSON에 넣으십시오. 로컬 ZIP은 archivePath로 지정합니다.'
        Write-BuildLog $Log '.\scripts\windows\Install-BuildDependencies.ps1 -Approved -IncludeInstaller -NsisPluginPins ".\local-nsis-pins.json"'
        Write-BuildLog $Log '고정값을 확보할 수 없으면 docs/WINDOWS-X64-BUILD.md의 NSIS 플러그인 수동 절차를 따르십시오.'
    }
}

function Import-VisualStudioEnvironment($Configuration, $Log) {
    $env:PERSONALAPO_VSDEVCMD = $Configuration.DevCmd
    $command = 'call "%PERSONALAPO_VSDEVCMD%" -no_logo -arch=x64 -host_arch=x64 -vcvars_ver={0} -winsdk={1} 1>&2 && set' -f $Configuration.Toolset, $Configuration.Sdk
    $result = Invoke-NativeCapture $env:ComSpec ("/d /u /c $command") -CmdUnicode
    $status = $result.ExitCode
    if ($result.StdErr) { Write-BuildLog $Log $result.StdErr }
    foreach ($entry in ($result.StdOut -split '\r?\n')) {
        if ($entry -match '^([^=]+)=(.*)$') {
            if ($status -eq 0) { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process') }
        } elseif ($entry) {
            Write-BuildLog $Log $entry
        }
    }
    if ($status -ne 0 -or $env:VSCMD_ARG_TGT_ARCH -ne 'x64' -or
        "$env:WindowsSDKVersion".TrimEnd('\') -ne $Configuration.Sdk -or
        "$env:VCToolsVersion".TrimEnd('\') -ne $Configuration.Toolset) {
        throw "VS 개발 환경 초기화 실패 또는 선택한 SDK / 도구 집합과 불일치. 로그: $Log"
    }
}
