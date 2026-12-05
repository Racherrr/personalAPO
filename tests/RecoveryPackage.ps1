$ErrorActionPreference = 'Stop'
$workspace = Join-Path ([IO.Path]::GetTempPath()) ('papo-recovery-' + [guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory -Path "$workspace/scripts/windows","$workspace/x64/Release"
$previousProgramFiles = $env:ProgramFiles
$env:ProgramFiles = $workspace
foreach ($file in 'DevApoLifecycle.ps1','New-DevApoPackage.ps1','Update-DevApoDeviceSelector.ps1') {
    $source = Join-Path (Join-Path (Split-Path $PSScriptRoot) 'scripts/windows') $file
    $tokens = $errors = $null
    $null = [Management.Automation.Language.Parser]::ParseFile((Resolve-Path $source).Path, [ref]$tokens, [ref]$errors)
    if ($errors.Count) { throw ($errors -join '; ') }
    Copy-Item -LiteralPath $source -Destination "$workspace/scripts/windows/$file"
}
try {
    foreach ($name in 'PersonalApoRecovery.exe','DeviceSelector.exe') {
        $helper = $name -eq 'PersonalApoRecovery.exe'
        Set-Content "$workspace/x64/Release/$name" 'mock executable'
        $package = "$workspace/package-$name"
        $hash = & "$workspace/scripts/windows/New-DevApoPackage.ps1" -PackageDirectory $package -RecoveryHelperOnly:$helper -DeviceSelectorOnly:(!$helper)
        $out = Get-ChildItem -LiteralPath $package
        if ($out.Count -ne 2 -or !(Test-Path "$package/$name")) { throw 'Unexpected payload.' }
        & "$workspace/scripts/windows/Update-DevApoDeviceSelector.ps1" -RecoveryHelperOnly:$helper -PackageDirectory $package -ManifestSha256 $hash.Hash -WhatIf
        try {
            & "$workspace/scripts/windows/Update-DevApoDeviceSelector.ps1" -RecoveryHelperOnly:$helper -PackageDirectory $package -ManifestSha256 ('0' * 64) -WhatIf
            throw 'Accepted a mismatched hash.'
        } catch {
            if ($_ -notmatch 'approved package manifest hash does not match') { throw }
        }
        if (Test-Path "$workspace/personalAPO-Dev") { throw 'Preview modified the installation.' }
        Set-Content "$package/$name" 'changed after approval'
        try {
            & "$workspace/scripts/windows/Update-DevApoDeviceSelector.ps1" -RecoveryHelperOnly:$helper -PackageDirectory $package -ManifestSha256 $hash.Hash -WhatIf
            throw 'Accepted a changed executable.'
        } catch {
            if ($_ -notmatch 'executable does not match the approved manifest') { throw }
        }
        "PASS $name package scope, manifest, altered payload rejection and read-only preview"
    }
} finally {
    $env:ProgramFiles = $previousProgramFiles
    Remove-Item -LiteralPath $workspace -Recurse -Force
}
