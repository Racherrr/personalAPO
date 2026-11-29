# This test intercepts process launch and makes no Windows system changes.
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot
$previousProgramFiles = $env:ProgramFiles
try {
    if (!$env:ProgramFiles) { $env:ProgramFiles = [IO.Path]::GetTempPath() }
    . (Join-Path $repo 'scripts/windows/DevApoLifecycle.ps1')
    $Bin = Join-Path $env:ProgramFiles 'personalAPO Dev Test'
    $dll = Join-Path $Bin 'EqualizerAPO.dll'
    function Assert-DevProtected([string]$Path) {}
    function Assert-DevAmd64([string]$Path) {}
    function Join-Path($Path, $ChildPath) {
        if (!$Path) { return $ChildPath }
        Microsoft.PowerShell.Management\Join-Path -Path $Path -ChildPath $ChildPath
    }
    function Start-Process($FilePath, $ArgumentList, $WorkingDirectory, [switch]$Wait, [switch]$PassThru) {
        if ($FilePath -ne (Join-Path ([Environment]::SystemDirectory) 'regsvr32.exe') -or
            $ArgumentList -cne $expected -or $WorkingDirectory -ne $Bin -or !$Wait -or !$PassThru) {
            throw "Unexpected invocation: $FilePath $ArgumentList ($WorkingDirectory). Expected arguments: $expected"
        }
        $script:launches++
        return [pscustomobject]@{ ExitCode = $exitCode }
    }

    $launches = 0
    $exitCode = 0
    $expected = '/s "' + $dll + '"'
    Invoke-DevRegistration $false
    $expected = '/u /s "' + $dll + '"'
    Invoke-DevRegistration $true
    $expected = '"' + $dll + '"'
    Invoke-DevRegistration $false -Diagnostic
    $expected = '/u "' + $dll + '"'
    Invoke-DevRegistration $true -Diagnostic
    $expected = '/s "' + $dll + '"'
    $exitCode = 1
    try {
        Invoke-DevRegistration $false
        throw 'Expected a registration failure'
    } catch {
        if ($_ -notmatch 'regsvr32 failed \(1\).*DllRegisterServer.*Working directory.*-RegistrationDiagnostics') { throw }
    }
    if ($launches -ne 5) { throw "Expected five launches, got $launches" }
    Write-Output 'Dev APO registration argument and failure tests passed.'
} finally {
    $env:ProgramFiles = $previousProgramFiles
}
