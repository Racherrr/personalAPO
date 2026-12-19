#Requires -Version 5.1
param([Parameter(Mandatory)][string]$TestDirectory,[Parameter(Mandatory)][string]$Stage)
$ErrorActionPreference = 'Stop'
function Invoke-Wizard([string]$Executable,[string]$Log) {
    $argsList = '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /LOG="' + $TestDirectory + '\' + $Log + '.log"'
    $process = Start-Process -FilePath $Executable -ArgumentList $argsList -Wait -WindowStyle Hidden -PassThru
    return $process.ExitCode
}
$setup = Join-Path $TestDirectory 'smoke.exe'
$app = Join-Path $TestDirectory 'app'
$uninstall = Join-Path $app 'unins000.exe'
$link = Join-Path $TestDirectory 'personalAPO.lnk'
$bad = Join-Path $TestDirectory 'break-payload'
$null = New-Item -ItemType File -Path $bad
if ((Invoke-Wizard $setup 'invalid') -eq 0 -or (Test-Path $app) -or (Test-Path $link)) { throw 'Invalid package accepted.' }
Remove-Item -LiteralPath $bad
Write-Output 'PASS rejected damaged engine before installation'
foreach ($pass in 'install','reinstall') {
    if ((Invoke-Wizard $setup $pass) -ne 0) { throw "Failed $pass in $TestDirectory" }
    if (Select-String -LiteralPath "$TestDirectory\$pass.log" -Pattern 'Exception message:|Runtime error') { throw 'Installer exception.' }
    foreach ($component in 'PersonalApoShortcut.exe','GameShortcut.ps1') {
        if (!(Test-Path -LiteralPath "$app\$component" -PathType Leaf)) { throw "Missing $component" }
    }
    $shortcut = (New-Object -ComObject WScript.Shell).CreateShortcut($link)
    if ($shortcut.TargetPath -ne "$app\personalAPO.exe" -or $shortcut.Arguments -or $shortcut.WorkingDirectory -ne $app) {
        throw 'Incorrect shortcut.'
    }
    foreach ($file in Get-ChildItem "$Stage\application" -File -Recurse) {
        $path = $app + $file.FullName.Substring("$Stage\application".Length)
        if ((Get-FileHash -LiteralPath $path).Hash -ne (Get-FileHash -LiteralPath $file.FullName).Hash) { throw "Mismatch: $path" }
    }
    if (Test-Path "$app\maintenance\payload\manifest.json") { throw 'Staged files were retained.' }
    Write-Output "PASS $pass, shortcut and application hashes"
}
$stop = Join-Path $TestDirectory 'simulate-failure'
$null = New-Item -ItemType File -Path $stop
$null = Invoke-Wizard $uninstall 'cancel'
if (!(Test-Path $uninstall) -or !(Test-Path $link) -or !(Test-Path "$app\personalAPO.exe")) { throw 'Abort did not preserve setup.' }
Write-Output 'PASS removal blocked before file changes'
Remove-Item -LiteralPath $stop
if ((Invoke-Wizard $uninstall 'uninstall') -ne 0) { throw 'Removal failed.' }
if ((Test-Path $link) -or (Test-Path $app)) { throw 'Files remain.' }
Write-Output 'PASS removal and shortcut cleanup'
