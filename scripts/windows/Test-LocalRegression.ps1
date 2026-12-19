#Requires -Version 5.1
param(
    [Parameter(Mandatory)][string[]]$Test,
    [string]$QtRoot,
    [ValidatePattern('^10\.0\.\d+\.\d+$')][string]$SdkVersion
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\BuildEnvironment.ps1"

$nativeTests = @{
    AudioServiceRestart = @()
    ManagerAppLaunch = @()
    ManagerCycleInput = @()
    ManagerAutoRecovery = @()
    ManagerBootRecovery = @()
    BootFxWindows = @('Manager\Reconstruction.cpp','Manager\AudioStatus.cpp','Manager\IdentityProperties.cpp',
        'Manager\SlotObservation.cpp','cfgmgr32.lib','setupapi.lib','advapi32.lib','ole32.lib','bcrypt.lib',
        'shell32.lib','uuid.lib','user32.lib','KtmW32.lib')
    BootEligibilityWindows = @('Manager\AudioStatus.cpp','Manager\IdentityProperties.cpp','Manager\SlotObservation.cpp',
        'Manager\TargetSettings.cpp','cfgmgr32.lib','setupapi.lib','advapi32.lib','ole32.lib','bcrypt.lib','shell32.lib','uuid.lib','user32.lib')
    ManagerDeviceIdentity = @()
    ManagerEndpointMigration = @()
    ManagerReconstruction = @()
    ManagerSlotRepair = @()
    ManagerTargetFormat = @()
    ManagerTray = @('gdi32.lib','user32.lib')
    RegistryWatcherWindows = @('Manager\RegistryWatcher.cpp','advapi32.lib','user32.lib','ole32.lib')
    RecoveryAuthorizationWindows = @('advapi32.lib','ole32.lib','bcrypt.lib','shell32.lib')
}
$uiTests = @('PersonalApoAudition','PersonalApoComparison','PersonalApoConfig','PersonalApoDefaults','PersonalApoCycle','PersonalApoLayout',
    'PersonalApoGraphs','PersonalApoInlineEditor','PersonalApoMigration','PersonalApoMigrationTransaction',
    'PersonalApoOutputAnalysis','PersonalApoToggle')
foreach ($name in $Test) {
    if (!$nativeTests.ContainsKey($name) -and $name -notin $uiTests) { throw "Unknown regression fixture: $name" }
}
$useQt = @($Test | Where-Object { $_ -in $uiTests }).Count -gt 0
$target = if ($useQt) { 'UI' } else { 'Manager' }
$config = Get-BuildEnvironment $target $QtRoot '' $SdkVersion
if ($config.Checks | Where-Object { !$_.Path -and $_.Id -in 'vs','sdk','qt' }) {
    throw "Check the $target build environment before running these fixtures."
}

$before = [Environment]::GetEnvironmentVariables('Process')
$log = New-BuildLog 'regression'
$run = (New-Item -ItemType Directory -Force -Path (Join-Path $PersonalApoRoot 'build-windows-tests')).FullName
Push-Location $run
try {
    Import-VisualStudioEnvironment $config $log
    foreach ($name in 'CL','_CL_','LINK','_LINK_') { [Environment]::SetEnvironmentVariable($name,$null,'Process') }
    $cl = (Get-Command cl.exe -CommandType Application).Source
    $flags = @('/nologo','/EHsc','/std:c++17','/permissive-','/Zc:__cplusplus','/utf-8','/MD',
        '/D_WIN32_WINNT=0x0A00','/DNOMINMAX',"/I$PersonalApoRoot")
    if ($useQt) {
        $env:PATH = "$(Join-Path $config.Qt 'bin');$env:PATH"
        $env:QT_QPA_PLATFORM = 'offscreen'
        $env:QT_PLUGIN_PATH = Join-Path $config.Qt 'plugins'
        $uiBuild = Join-Path $PersonalApoRoot 'build-PersonalApoEditor'
        $makefile = Join-Path $uiBuild 'Makefile.Release'
        if (!(Test-Files $uiBuild @('Makefile.Release','release\PersonalApoUI.exe'))) {
            throw 'Build the UI target before running Qt regression fixtures.'
        }
        $makefileText = Get-Content -Raw -LiteralPath $makefile
        $objectLines = [regex]::Match($makefileText, '(?m)^OBJECTS\s*=[^\r\n]*(?:(?<=\\)\r?\n[^\r\n]*)*').Value
        $uiObjects = @([regex]::Matches($objectLines, 'release\\[\w-]+\.obj') |
            Where-Object Value -ne 'release\PersonalApoUiMain.obj' |
            ForEach-Object { Join-Path $uiBuild $_.Value })
        if (!$uiObjects.Count) { throw "Cannot read object paths from $makefile" }
        $qtFlags = @('/DQT_NO_DEBUG',"/I$(Join-Path $config.Qt 'include')")
        $libraries = @('dwmapi.lib','advapi32.lib','shell32.lib','user32.lib','dbghelp.lib','ole32.lib',
            'shlwapi.lib','authz.lib','crypt32.lib','version.lib')
        foreach ($module in 'Core','Gui','Widgets','Network') {
            $qtFlags += "/I$(Join-Path $config.Qt "include\Qt$module")"
            $libraries += Join-Path $config.Qt "lib\Qt6$module.lib"
        }
    }

    $failures = @()
    foreach ($name in $Test) {
        try {
            $fixture = Join-Path $PersonalApoRoot "tests\$name.cpp"
            $exe = Join-Path $run "$name.exe"
            $compileArgs = $flags
            if ($name -in $uiTests) {
                $compileArgs += $qtFlags
                $dependencies = $uiObjects
                if ($name -in 'PersonalApoLayout','PersonalApoCycle') {
                    $configSource = Join-Path $PersonalApoRoot 'Core\Config\ApoConfig.cpp'
                    Invoke-BuildTool $cl ($compileArgs + @('/c','/DinstalledConfigPath=productionConfigPath','/FoApoLayout.obj',$configSource)) $log
                    $dependencies = @('ApoLayout.obj') + @($uiObjects |
                        Where-Object { [IO.Path]::GetFileNameWithoutExtension($_) -notin 'ManagerClient','ApoConfig' })
                }
                if ($name -eq 'PersonalApoMigrationTransaction') {
                    $configSource = Join-Path $PersonalApoRoot 'Core\Config\ApoConfig.cpp'
                    Invoke-BuildTool $cl ($compileArgs + @('/c','/DinstalledConfigPath=productionConfigPath','/FoApoConfigFixture.obj',$configSource)) $log
                    $dependencies = @('ApoConfigFixture.obj') + @($uiObjects |
                        Where-Object { [IO.Path]::GetFileNameWithoutExtension($_) -in 'MigrationConfig','MigrationTransaction','TrustedVst' })
                }
                $compileArgs += $dependencies + $libraries
            } else {
                $compileArgs += @($nativeTests[$name] | ForEach-Object {
                    if ($_ -like '*.cpp') { Join-Path $PersonalApoRoot $_ } else { $_ }
                })
            }
            Invoke-BuildTool $cl ($compileArgs + @($fixture,"/Fe$exe")) $log
            Invoke-BuildTool $exe @() $log
            Write-Host "PASS $name"
        } catch {
            Write-Host "FAIL $($name): $_"
            $failures += $name
        }
    }
    if ($failures) { throw "Failed regressions: $($failures -join ', '). Log: $log" }
} finally {
    Pop-Location
    foreach ($key in [Environment]::GetEnvironmentVariables('Process').Keys) {
        if (!$before.ContainsKey($key)) { [Environment]::SetEnvironmentVariable($key,$null,'Process') }
    }
    foreach ($key in $before.Keys) { [Environment]::SetEnvironmentVariable($key,$before[$key],'Process') }
}
