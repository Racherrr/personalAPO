#Requires -Version 5.1
function Get-LocalAppFiles([string]$Directory) {
    foreach ($item in Get-ChildItem -LiteralPath $Directory -Force) {
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw "Unexpected link in application folder: $($item.FullName)"
        }
        if ($item.PSIsContainer) { Get-LocalAppFiles $item.FullName }
        else { $item }
    }
}

function Assert-LocalAppHashes($Directory, $Hashes) {
    foreach ($name in $Hashes.Keys) {
        if ((Get-FileHash -LiteralPath (Join-Path $Directory $name) -Algorithm SHA256).Hash -ne $Hashes[$name]) {
            throw "Application file verification failed: $name"
        }
    }
}

function Request-LocalManagerExit($Directory) {
    # Leave any open editor and its drafts under user control.
    if (Get-Process -Name PersonalApoUI -ErrorAction SilentlyContinue) { return }
    $exe = Join-Path $Directory 'personalAPO.exe'
    $manager = Get-Process -Name personalAPO -ErrorAction SilentlyContinue |
        Where-Object { $_.Path -eq $exe -and $_.SessionId -eq [Diagnostics.Process]::GetCurrentProcess().SessionId }
    if (!$manager) { return }
    if (!('LocalApo.ManagerWindow' -as [type])) {
        Add-Type -Namespace LocalApo -Name ManagerWindow -MemberDefinition @'
        [System.Runtime.InteropServices.DllImport("user32.dll", CharSet=System.Runtime.InteropServices.CharSet.Unicode)]
        public static extern System.IntPtr FindWindow(string cls, string title);
        [System.Runtime.InteropServices.DllImport("user32.dll")]
        public static extern uint GetWindowThreadProcessId(System.IntPtr h, out uint pid);
        [System.Runtime.InteropServices.DllImport("user32.dll", EntryPoint="PostMessageW")]
        public static extern bool PostMessage(System.IntPtr h, uint msg, System.IntPtr w, System.IntPtr l);
'@
    }
    $window = [LocalApo.ManagerWindow]::FindWindow('personalAPO.Manager.Window','personalAPO Manager')
    [uint32]$owner = 0
    [void][LocalApo.ManagerWindow]::GetWindowThreadProcessId($window,[ref]$owner)
    if ($owner -and $owner -in $manager.Id) {
        # WM_CLOSE follows the same shutdown path as the tray Exit command.
        [void][LocalApo.ManagerWindow]::PostMessage($window,0x10,[IntPtr]::Zero,[IntPtr]::Zero)
        [void]($manager | Where-Object Id -eq $owner).WaitForExit(3000)
    }
}

function Publish-LocalUI([string]$Stage, [int]$WaitSeconds = 60) {
    $release = Split-Path -Parent $Stage
    $app = Join-Path $release 'personalAPO-app'
    $backup = "$Stage-previous"
    $hashes = @{}
    foreach ($file in Get-LocalAppFiles $Stage) {
        if (!$file.Length) { throw "Empty application file: $file" }
        $hashes[$file.FullName.Substring($Stage.Length + 1)] = (Get-FileHash -LiteralPath $file.FullName).Hash
    }
    foreach ($name in 'personalAPO.exe','PersonalApoUI.exe','Qt6Core.dll','Qt6Gui.dll',
                      'Qt6Widgets.dll','Qt6Network.dll','platforms\qwindows.dll') {
        if (!$hashes.ContainsKey($name)) { throw "Missing application file: $name" }
    }

    $saved = $false
    $installed = $false
    try {
        if (Test-Path -LiteralPath $app) {
            if ((Get-Item -LiteralPath $app -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) {
                throw "Cannot replace a linked application folder: $app"
            }
            $timer = [Diagnostics.Stopwatch]::StartNew()
            $warned = $false
            while ($true) {
                Request-LocalManagerExit $app
                try {
                    foreach ($file in Get-LocalAppFiles $app) {
                        $access = if ($file.Extension -in '.exe','.dll') { 'ReadWrite' } else { 'Read' }
                        [IO.File]::Open($file.FullName,'Open',$access,'None').Dispose()
                    }
                    [IO.Directory]::Move($app, $backup)
                    $saved = $true
                    break
                } catch [IO.IOException], [UnauthorizedAccessException] {
                    if ($timer.Elapsed.TotalSeconds -ge $WaitSeconds) { throw }
                    if (!$warned) {
                        Write-Warning "Close personalAPO from the tray. Waiting up to $WaitSeconds seconds for file locks."
                        $warned = $true
                    }
                    Start-Sleep -Seconds 1
                }
            }
            # Keep non-package files at their original relative paths as well as in the backup.
            foreach ($file in Get-LocalAppFiles $backup) {
                $name = $file.FullName.Substring($backup.Length + 1)
                if ($hashes.ContainsKey($name)) { continue }
                $target = Join-Path $Stage $name
                [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target))
                [IO.File]::Copy($file.FullName, $target)
                $hashes[$name] = (Get-FileHash -LiteralPath $file.FullName).Hash
            }
        }
        [IO.Directory]::Move($Stage, $app)
        $installed = $true
        Assert-LocalAppHashes $app $hashes
    } catch {
        $failure = $_
        try {
            if ($installed) { [IO.Directory]::Move($app, $Stage) }
            if ($saved) { [IO.Directory]::Move($backup, $app) }
        } catch { throw "Rollback blocked. Previous folder: $backup. Error: $_. Original failure: $failure" }
        throw $failure
    }
    if ($saved) { Write-Host "Previous application: $backup" }
}
