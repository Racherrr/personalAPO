#Requires -Version 5.1
param(
    [ValidateSet(44100,48000,96000)][int]$SampleRate=48000,
    [ValidateSet(1,2)][int]$Channels=2,
    [ValidateSet(16,32,64,128,256,512,1024,2048,4096)][int]$BlockFrames=256,
    [ValidateRange(1,30)][int]$Seconds=5,
    [ValidateRange(1,20)][int]$Trials=5,
    [ValidatePattern('^10\.0\.\d+\.\d+$')][string]$SdkVersion='10.0.26100.0'
)
$ErrorActionPreference='Stop'
. "$PSScriptRoot\BuildEnvironment.ps1"
Assert-Windows
$log=New-BuildLog 'dsp-baseline'
$config=Get-BuildEnvironment 'Benchmark' '' '' $SdkVersion
$missing=@($config.Checks | Where-Object { $_.Id -ne 'tclap' -and !$_.Path })
if ($missing) {
    Write-EnvironmentReport $config $log
    throw 'VS 또는 DSP 빌드 의존성을 먼저 준비하십시오.'
}
$common=Join-Path $PersonalApoRoot 'x64\Release\Common.lib'
if (!(Test-Path -LiteralPath $common -PathType Leaf)) {
    throw '현재 소스에서 Original 또는 Benchmark x64 Release를 빌드해 Common.lib를 준비하십시오.'
}
$run=Join-Path $PersonalApoRoot ('build-dsp-baseline\' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [guid]::NewGuid())
$null=New-Item -ItemType Directory -Path $run
$before=[Environment]::GetEnvironmentVariables('Process')
Push-Location $PersonalApoRoot
try {
    Import-VisualStudioEnvironment $config $log
    foreach ($name in 'CL','_CL_','LINK','_LINK_') { [Environment]::SetEnvironmentVariable($name,$null,'Process') }
    $cl=Join-Path $env:VCToolsInstallDir 'bin\Hostx64\x64\cl.exe'
    $source=Join-Path $PSScriptRoot 'baseline\DspBaseline.cpp'
    $exe=Join-Path $run 'DspBaseline.exe'
    # Match the standalone Benchmark build of MemoryHelper (without USE_WINDDK).
    $memoryHelper=Join-Path $PersonalApoRoot 'helpers\MemoryHelper.cpp'
    # Link a test-only copy ahead of Common.lib so its RegistryHelper object is not extracted.
    $registrySource=Join-Path $PersonalApoRoot 'helpers\RegistryHelper.cpp'
    $registryCopy=Join-Path $run 'BaselineRegistryHelper.cpp'
    $registryText=[IO.File]::ReadAllText($registrySource)
    $readValue=[regex]'(?m)^wstring RegistryHelper::readValue\(wstring key, wstring valuename\)\r?\n\{'
    $matches=$readValue.Matches($registryText)
    if ($matches.Count -ne 1) { throw 'RegistryHelper::readValue 변경으로 측정용 설정 경로를 주입할 수 없습니다.' }
    $override=@'

    // Only the baseline executable supplies this directory.
    if (key == APP_REGPATH && valuename == L"ConfigPath")
    {
        extern std::wstring dspBaselineConfigDirectory;
        return dspBaselineConfigDirectory;
    }
'@
    $insertAt=$matches[0].Index + $matches[0].Length
    [IO.File]::WriteAllText($registryCopy,$registryText.Insert($insertAt,$override))
    $sources=@($source,$memoryHelper,$registrySource,$registryCopy,$common)
    $argsCl=@('/nologo','/EHsc','/O2','/MD','/std:c++17','/DNDEBUG','/DUNICODE','/D_UNICODE','/DNOMINMAX',
        "/I$PersonalApoRoot","/I$PersonalApoRoot\helpers","/Fo$run\","/Fe$exe",$source,$memoryHelper,$registryCopy,$common)
    foreach ($dependency in $NativeDependencies) {
        $path=$config.NativePaths[$dependency.Id]
        $argsCl += "/I$(Join-Path $path $dependency.Headers)"
        $library=Join-Path $path $dependency.Files[1]
        $argsCl += $library
        $sources += $library
    }
    foreach ($name in 'sndfile.dll','fftw3f.dll') {
        $dll=Join-Path $PersonalApoRoot "Setup\lib64\$name"
        Copy-Item -LiteralPath $dll -Destination $run
        $sources += $dll
    }
    $git=Get-Command git.exe -CommandType Application -ErrorAction Stop | Select-Object -First 1
    $revision=Invoke-NativeCapture $git.Source 'rev-parse HEAD'
    $status=Invoke-NativeCapture $git.Source 'status --porcelain'
    if ($revision.ExitCode -ne 0 -or $status.ExitCode -ne 0) { throw 'Git 기준 커밋과 작업트리 상태를 읽을 수 없습니다.' }
    [pscustomobject]@{
        collectedUtc=[DateTime]::UtcNow.ToString('o')
        sourceCommit=$revision.StdOut.Trim()
        gitStatus=$status.StdOut.Trim()
        windowsVersion=[Environment]::OSVersion.VersionString
        cpu=@(Get-CimInstance Win32_Processor | Select-Object -ExpandProperty Name)
        logicalProcessors=[Environment]::ProcessorCount
        activePowerScheme=(Invoke-NativeCapture (Join-Path $env:SystemRoot 'System32\powercfg.exe') '/getactivescheme').StdOut.Trim()
        toolset=$config.Toolset; sdk=$config.Sdk
        sampleRate=$SampleRate; channels=$Channels; blockFrames=$BlockFrames
        requestedSeconds=$Seconds; trials=$Trials; warmupTrialsPerScenario=1
        buildLog=$log
        files=@(Get-FileHash -LiteralPath $sources | Select-Object Path,Hash)
    } | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $run 'metadata.json') -Encoding UTF8
    Write-BuildLog $log "측정 산출물: $run"
    Invoke-BuildTool $cl ($argsCl + @('/link','/LTCG','version.lib','Shlwapi.lib','authz.lib','crypt32.lib','dbghelp.lib',
        'user32.lib','advapi32.lib','shell32.lib','ole32.lib','oleaut32.lib','uuid.lib','winmm.lib')) $log
    Invoke-BuildTool $exe @($run,$SampleRate,$Channels,$BlockFrames,$Seconds,$Trials) $log
} finally {
    Pop-Location
    foreach ($key in [Environment]::GetEnvironmentVariables('Process').Keys) {
        if (!$before.ContainsKey($key)) { [Environment]::SetEnvironmentVariable($key,$null,'Process') }
    }
    foreach ($key in $before.Keys) { [Environment]::SetEnvironmentVariable($key,$before[$key],'Process') }
}
