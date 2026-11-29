$PersonalApoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$TclapRevision = 'c7cbdcbc4d56560f73efc387d1f8cef07912f893'
$TclapDirectory = Join-Path $PersonalApoRoot 'build-windows-deps\tclap-1.2.4'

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
    $Message | Out-File -LiteralPath $Log -Encoding utf8 -Append
    Write-Host $Message
}

function Invoke-BuildTool($Exe, [string[]]$Arguments, $Log) {
    Write-BuildLog $Log "$Exe $($Arguments -join ' ')"
    $ErrorActionPreference = 'Continue'
    $PSNativeCommandUseErrorActionPreference = $false
    $global:LASTEXITCODE = $null
    & $Exe @Arguments 2>&1 | ForEach-Object { Write-BuildLog $Log ([string]$_) }
    if ($null -eq $LASTEXITCODE -or $LASTEXITCODE -ne 0) {
        throw "명령 실패 (종료 코드 $LASTEXITCODE). 로그: $Log"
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
            'Microsoft.VisualStudio.Component.VC.Tools.x86.x64','-property','installationPath')
        $vs = & $vswhere @vsArgs | Select-Object -First 1
        if ($vs) {
            $devCmd = Find-File @("$vs\Common7\Tools\VsDevCmd.bat")
            $msbuild = Find-File @("$vs\MSBuild\Current\Bin\amd64\MSBuild.exe")
            $toolset = Get-ChildItem -LiteralPath "$vs\VC\Tools\MSVC" -Directory -ErrorAction SilentlyContinue |
                Where-Object { $_.Name -match '^14\.(3[0-9]|4[0-9])\.' -and
                    (Test-Files $_.FullName @('bin\Hostx64\x64\cl.exe','bin\Hostx64\x64\link.exe')) } |
                Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
        }
    }
    $kits = (Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\Microsoft\Windows Kits\Installed Roots' -Name KitsRoot10 -ErrorAction SilentlyContinue).KitsRoot10
    if (!$kits) { $kits = "$programFiles86\Windows Kits\10" }
    $sdk = Get-ChildItem -LiteralPath (Join-Path $kits 'Include') -Directory -ErrorAction SilentlyContinue |
        Where-Object {
            $version = $_.Name
            $version -match '^10\.0\.\d+\.\d+$' -and (!$SdkVersion -or $version -eq $SdkVersion) -and
            (Test-Files $_.FullName @('um\Windows.h','um\audioenginebaseapo.h','um\BaseAudioProcessingObject.h','ucrt\stdio.h')) -and
            (Test-Files (Join-Path $kits "Lib\$version") @('um\x64\AudioBaseProcessingObject.lib',
                'um\x64\audiomediatypecrt.lib','um\x64\audioeng.lib','um\x64\wmcodecdspuuid.lib','ucrt\x64\ucrt.lib'))
        } | Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1

    # The original .vcxproj and .pro files name C:\Program Files explicitly.
    $snd = 'C:\Program Files\libsndfile'
    $fftw = 'C:\Program Files\fftw'
    $mu = 'C:\Program Files\muparserx_v3_0_1'
    $tclap = $null
    $rows = @(
        [pscustomobject]@{ Name='Visual Studio 2022 / MSBuild'; Path=$msbuild; Mode='수동' }
        [pscustomobject]@{ Name='VS 2022 개발 환경 (VsDevCmd)'; Path=$devCmd; Mode='수동' }
        [pscustomobject]@{ Name='MSVC v143 x64'; Path=$toolset.FullName; Mode='수동' }
        [pscustomobject]@{ Name="Windows SDK 10.0 x64 (APO 라이브러리 포함, 요청 버전: $SdkVersion)"; Path=$sdk.FullName; Mode='수동' }
        [pscustomobject]@{ Name='libsndfile x64 (버전 미고정, sndfile.h / sndfile.lib)'; Path=$(if (Test-Files $snd @('include\sndfile.h','lib\sndfile.lib')) { $snd }); Mode='수동'; Expected=$snd }
        [pscustomobject]@{ Name='FFTW 3 단정밀도 x64 (세부 버전 미고정, fftw3.h / fftw3f.lib)'; Path=$(if (Test-Files $fftw @('include\fftw3.h','lib\fftw3f.lib')) { $fftw }); Mode='수동'; Expected=$fftw }
        [pscustomobject]@{ Name='muParserX 3.0.1 x64 Release (mpParser.h / muparserx.lib)'; Path=$(if (Test-Files $mu @('parser\mpParser.h','lib64\muparserx.lib')) { $mu }); Mode='수동'; Expected=$mu }
    )
    if ($Target -in 'Benchmark','Installer') {
        $tclap = Get-TclapHeader
        $rows += [pscustomobject]@{ Name='TCLAP 1.2.4 헤더'; Path=$tclap; Mode='승인 후 자동 (Git 필요)' }
    }

    $qt = $null
    $jom = $null
    $qtIntegration = $null
    if ($Target -ne 'Benchmark') {
        $qmakeOnPath = Get-Command qmake.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
        $qtRoots = if ($QtRoot) { @($QtRoot) } else {
            @($env:QT_ROOT, $env:QTDIR, 'C:\Qt\6.7.2\msvc2022_64',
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
        $integrationPaths = if ($QtMsBuild) { @($QtMsBuild) } else {
            @($env:QtMsBuild, "$env:LOCALAPPDATA\QtMsBuild",
                (Join-Path $PersonalApoRoot 'DeviceSelector\QtMsBuild'),
                (Join-Path $PersonalApoRoot 'UpdateChecker\QtMsBuild'))
        }
        foreach ($candidate in $integrationPaths) {
            if (Test-Files $candidate @('qt.props','qt.targets','qt_defaults.props')) {
                $qtIntegration = (Resolve-Path -LiteralPath $candidate).Path
                break
            }
        }
        $jom = Find-File @($env:JOM_EXE, 'C:\Qt\Tools\QtCreator\bin\jom\jom.exe',
            (Get-Command jom.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source)
        $rows += @(
            [pscustomobject]@{ Name='Qt 6.7.2 MSVC x64 (Core / Gui / Widgets / Network)'; Path=$qt; Mode='수동' }
            [pscustomobject]@{ Name='Qt/MSBuild (Qt VS Tools의 빌드 통합 파일)'; Path=$qtIntegration; Mode='수동' }
            [pscustomobject]@{ Name='jom (버전 미고정)'; Path=$jom; Mode='수동' }
        )
    }

    $nsis = $null
    if ($Target -eq 'Installer') {
        $nsis = Find-File @($env:MAKENSIS_EXE, "$programFiles86\NSIS\makensis.exe",
            "$env:ProgramFiles\NSIS\makensis.exe",
            (Get-Command makensis.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source)
        $nsisRoot = if ($nsis) { Split-Path $nsis }
        $rows += [pscustomobject]@{ Name='NSIS makensis (버전 미고정)'; Path=$nsis; Mode='수동' }
        foreach ($plugin in 'NSISpcre','AccessControl','nsArray') {
            $pluginPath = if ($nsisRoot) { Find-File @("$nsisRoot\Plugins\x86-ansi\$plugin.dll") }
            if ($plugin -in 'NSISpcre','nsArray' -and
                !(Test-Files $nsisRoot @("Include\$plugin.nsh"))) { $pluginPath = $null }
            $rows += [pscustomobject]@{ Name="NSIS $plugin (x86 ANSI, 버전 미고정)"; Path=$pluginPath; Mode='수동' }
        }
    }
    return [pscustomobject]@{
        Checks=$rows; DevCmd=$devCmd; MSBuild=$msbuild; Toolset=$toolset.Name; Sdk=$sdk.Name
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

function Import-VisualStudioEnvironment($Configuration, $Log) {
    $env:PERSONALAPO_VSDEVCMD = $Configuration.DevCmd
    $command = 'call "%PERSONALAPO_VSDEVCMD%" -no_logo -arch=x64 -host_arch=x64 -vcvars_ver={0} -winsdk={1} 1>&2 && set' -f $Configuration.Toolset, $Configuration.Sdk
    $ErrorActionPreference = 'Continue'
    $PSNativeCommandUseErrorActionPreference = $false
    $entries = & $env:ComSpec /d /c $command 2>&1
    $status = $LASTEXITCODE
    foreach ($entry in $entries) {
        if ($entry -is [string] -and $entry -match '^([^=]+)=(.*)$') {
            if ($status -eq 0) { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process') }
        } else {
            Write-BuildLog $Log ([string]$entry)
        }
    }
    if ($status -ne 0 -or $env:VSCMD_ARG_TGT_ARCH -ne 'x64' -or
        "$env:WindowsSDKVersion".TrimEnd('\') -ne $Configuration.Sdk -or
        "$env:VCToolsVersion".TrimEnd('\') -ne $Configuration.Toolset) {
        throw "VS 개발 환경 초기화 실패 또는 선택한 SDK / 도구 집합과 불일치. 로그: $Log"
    }
}
