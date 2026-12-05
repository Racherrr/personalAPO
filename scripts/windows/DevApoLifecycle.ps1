$DevKey = 'HKLM:\SOFTWARE\EqualizerAPO'
$AudioKey = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Audio'
$Ids = '{EACD2258-FCAC-4FF4-B36D-419E924A6D79}', '{EC1CC9CE-FAED-4822-828A-82A81A6F018F}'
$Root = Join-Path $env:ProgramFiles 'personalAPO-Dev'
$Bin = Join-Path $Root 'bin'
$Config = Join-Path $Root 'config'
$Marker = Join-Path $Root 'personalAPO-dev.owner'
$Binaries = @('EqualizerAPO.dll','DeviceSelector.exe','VoicemeeterClient.exe')
$Runtime = @('fftw3f.dll','sndfile.dll','msvcp140.dll','msvcp140_1.dll','msvcp140_2.dll',
    'Qt6Core.dll','Qt6Gui.dll','Qt6Network.dll','Qt6Svg.dll','Qt6Widgets.dll','vcruntime140.dll','vcruntime140_1.dll',
    'qt/iconengines/qsvgicon.dll','qt/imageformats/qico.dll','qt/imageformats/qsvg.dll',
    'qt/platforms/qwindows.dll','qt/styles/qmodernwindowsstyle.dll','qt/tls/qschannelbackend.dll')
$PrivilegedSids = 'S-1-5-18','S-1-5-32-544'

function Assert-DevAdministrator {
    if ($env:OS -ne 'Windows_NT' -or ![Environment]::Is64BitProcess -or $env:PROCESSOR_ARCHITECTURE -ne 'AMD64') {
        throw 'Use native Windows x64 PowerShell.'
    }
    $principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
    if (!$principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Run from an explicitly approved administrator console.'
    }
    $programFiles = (Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion').ProgramFilesDir
    if ($env:ProgramFiles -ne $programFiles -or
        ((Get-Item -LiteralPath $programFiles).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'Invalid Program Files path.'
    }
}

function Set-DevAcl([string]$Path, [bool]$EditableConfig) {
    $acl = New-Object Security.AccessControl.DirectorySecurity
    $acl.SetAccessRuleProtection($true, $false)
    $acl.SetOwner([Security.Principal.SecurityIdentifier]'S-1-5-32-544')
    foreach ($sid in ($PrivilegedSids + @('S-1-5-32-545','S-1-5-19'))) {
        $rights = if ($sid -in $PrivilegedSids) { 'FullControl' }
            elseif ($EditableConfig -and $sid -eq 'S-1-5-32-545') { 'Modify' }
            else { 'ReadAndExecute' }
        $rule = New-Object Security.AccessControl.FileSystemAccessRule(
            [Security.Principal.SecurityIdentifier]$sid, $rights, 'ContainerInherit,ObjectInherit', 'None', 'Allow')
        $acl.AddAccessRule($rule)
    }
    Set-Acl -LiteralPath $Path -AclObject $acl
}

function Assert-DevProtected([string]$Path) {
    $item = Get-Item -LiteralPath $Path -Force
    if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Unexpected reparse point: $Path" }
    $acl = Get-Acl -LiteralPath $Path
    if ($acl.GetOwner([Security.Principal.SecurityIdentifier]).Value -notin $PrivilegedSids) {
        throw "Untrusted owner: $Path"
    }
    foreach ($rule in $acl.GetAccessRules($true, $true, [Security.Principal.SecurityIdentifier])) {
        if ($rule.AccessControlType -eq 'Allow' -and $rule.IdentityReference.Value -notin $PrivilegedSids -and
            ([int]$rule.FileSystemRights -band 0xD0156)) { throw "Untrusted write permission: $Path" }
    }
}

function Assert-DevTree([string]$Path) {
    Assert-DevProtected $Path
    foreach ($entry in Get-ChildItem -LiteralPath $Path -Force) {
        if ($entry.PSIsContainer) { Assert-DevTree $entry.FullName }
        else { Assert-DevProtected $entry.FullName }
    }
}

function Assert-DevRoot {
    Assert-DevProtected $Root
    Assert-DevProtected $Marker
    if ([IO.File]::ReadAllText($Marker) -ne 'personalAPO-Dev-v1') { throw 'Invalid root ownership marker.' }
}

function Get-DevRegistrationPaths {
    foreach ($id in $Ids) {
        "HKLM:\SOFTWARE\Classes\CLSID\$id"
        "HKLM:\SOFTWARE\Classes\AudioEngine\AudioProcessingObjects\$id"
        "HKLM:\SOFTWARE\Classes\WOW6432Node\CLSID\$id"
        "HKLM:\SOFTWARE\Classes\WOW6432Node\AudioEngine\AudioProcessingObjects\$id"
    }
}

function Test-DevRegistration {
    foreach ($id in $Ids) {
        $com = Get-Item -LiteralPath "HKLM:\SOFTWARE\Classes\CLSID\$id\InprocServer32" -ErrorAction SilentlyContinue
        if (!$com -or $com.GetValue('') -ne (Join-Path $Bin 'EqualizerAPO.dll') -or
            !(Test-Path -LiteralPath "HKLM:\SOFTWARE\Classes\AudioEngine\AudioProcessingObjects\$id")) { return $false }
    }
    return $true
}

function Invoke-DevRegistration([bool]$Remove, [switch]$Diagnostic) {
    $dll = Join-Path $Bin 'EqualizerAPO.dll'
    Assert-DevProtected $Bin
    Assert-DevProtected $dll
    Assert-DevAmd64 $dll

    $system = [Environment]::SystemDirectory
    $exe = Join-Path $system 'regsvr32.exe'
    $arguments = @()
    if ($Remove) { $arguments += '/u' }
    if (!$Diagnostic) { $arguments += '/s' }
    $arguments += '"' + $dll + '"'
    $commandLine = $arguments -join ' '
    $operation = if ($Remove) { 'DllUnregisterServer' } else { 'DllRegisterServer' }
    $details = "Command: `"$exe`" $commandLine. Working directory: `"$Bin`"."
    if ($Diagnostic) {
        Write-Host "$operation (AMD64 DLL). $details"
        Write-Host ('System UCRT (ucrtbase.dll) present: ' +
            (Test-Path -LiteralPath (Join-Path $system 'ucrtbase.dll') -PathType Leaf))
        Write-Host 'Record the RegSvr32 dialog text and any HRESULT before dismissing it.'
    }
    try {
        $process = Start-Process -FilePath $exe -ArgumentList $commandLine -WorkingDirectory $Bin -Wait -PassThru
    } catch {
        throw "Could not start regsvr32 for ${operation}: $_. $details"
    }
    if ($process.ExitCode -ne 0) {
        $hint = if ($Diagnostic) { 'See the RegSvr32 dialog for the load, export, or HRESULT error.' }
            else { 'Use -RegistrationDiagnostics on the installer to see the RegSvr32 dialog.' }
        throw "regsvr32 failed ($($process.ExitCode)) while requesting $operation. $details $hint"
    }
}

function Assert-NoDevSlots {
    $child = Join-Path $DevKey 'Child APOs'
    if (Test-Path -LiteralPath $child) {
        $key = Get-Item -LiteralPath $child
        if ($key.ValueCount -or $key.SubKeyCount) { throw 'Remove device registrations using Device Selector first.' }
    }
    foreach ($direction in 'Render','Capture') {
        foreach ($endpoint in Get-ChildItem -LiteralPath "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\$direction") {
            $fxPath = Join-Path $endpoint.PSPath 'FxProperties'
            if (!(Test-Path -LiteralPath $fxPath)) { continue }
            $fx = Get-Item -LiteralPath $fxPath
            foreach ($value in $fx.GetValueNames()) {
                foreach ($part in @($fx.GetValue($value))) {
                    if ($part -is [string] -and $Ids -contains $part) {
                        throw "An APO slot is still registered: $($endpoint.PSChildName)."
                    }
                }
            }
        }
    }
}

function Restore-DevAudioProtection([bool]$Existed, [int]$OldValue) {
    $current = Get-ItemProperty -LiteralPath $AudioKey -Name DisableProtectedAudioDG -ErrorAction SilentlyContinue
    if (!$current -or $current.DisableProtectedAudioDG -ne 1) { return }
    if ($Existed) { Set-ItemProperty -LiteralPath $AudioKey -Name DisableProtectedAudioDG -Value $OldValue }
    else { Remove-ItemProperty -LiteralPath $AudioKey -Name DisableProtectedAudioDG }
}

function Set-DevOwner([string]$Path) {
    $acl = Get-Acl -LiteralPath $Path
    $acl.SetOwner([Security.Principal.SecurityIdentifier]'S-1-5-32-544')
    Set-Acl -LiteralPath $Path -AclObject $acl
}

function Read-DevManifest([string]$PackageDirectory, [string]$ExpectedHash,
    [string[]]$RequiredFiles = ($Binaries + $Runtime), [int]$Format = 1) {
    $bytes = [IO.File]::ReadAllBytes((Join-Path $PackageDirectory 'manifest.json'))
    $sha = [Security.Cryptography.SHA256]::Create()
    try { $actual = [BitConverter]::ToString($sha.ComputeHash($bytes)).Replace('-', '') }
    finally { $sha.Dispose() }
    if ($actual -ne $ExpectedHash) { throw 'The approved package manifest hash does not match.' }
    $manifest = [Text.Encoding]::UTF8.GetString($bytes).TrimStart([char]0xFEFF) | ConvertFrom-Json
    if ($manifest.format -ne $Format) { throw 'Unsupported package format.' }
    foreach ($name in $RequiredFiles) {
        $property = $manifest.files.PSObject.Properties[$name]
        if (!$property -or $property.Value -notmatch '^[0-9A-Fa-f]{64}$') { throw "Missing or invalid package hash: $name" }
    }
    return $manifest
}

function Assert-DevAmd64([string]$Path) {
    $reader = New-Object IO.BinaryReader([IO.File]::OpenRead($Path))
    try {
        if ($reader.ReadUInt16() -ne 0x5A4D) { throw "Invalid PE image: $Path" }
        $reader.BaseStream.Position = 0x3c
        $reader.BaseStream.Position = $reader.ReadUInt32()
        if ($reader.ReadUInt32() -ne 0x4550 -or $reader.ReadUInt16() -ne 0x8664) { throw "Expected AMD64 image: $Path" }
    } finally { $reader.Dispose() }
}

function Lock-DevLifecycle {
    $mutex = New-Object Threading.Mutex($false, 'Global\personalAPO.DevLifecycle.v1')
    try {
        if (!$mutex.WaitOne(0)) { throw 'Another development install or removal is running.' }
    } catch [Threading.AbandonedMutexException] {
        # Ownership was transferred. The caller will validate the previous operation's state.
    } catch {
        $mutex.Dispose()
        throw
    }
    return $mutex
}
