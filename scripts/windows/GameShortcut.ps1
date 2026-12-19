#Requires -Version 5.1
#Requires -RunAsAdministrator
param([Parameter(Mandatory)][ValidateSet('Enable','Disable','Uninstall')][string]$Mode,
    [ValidatePattern('^S-1-5-21-[0-9-]+$')][string]$Sid)
$ErrorActionPreference='Stop'
$env:PSModulePath="$PSHOME\Modules"
$user=[Security.Principal.WindowsIdentity]::GetCurrent()
if(($Mode -ne 'Uninstall' -and $user.User.Value -ne $Sid) -or $PSScriptRoot -ne "$env:ProgramFiles\personalAPO"){throw 'Account or install path mismatch'}
$name="personalAPO.Shortcut.$Sid"
$helper=Join-Path $PSScriptRoot 'PersonalApoShortcut.exe'
if($Mode -eq 'Uninstall'){
    $tasks=Get-ScheduledTask -TaskPath '\' | Where-Object {
        $_.TaskName -match '^personalAPO\.Shortcut\.S-1-5-21-[0-9-]+$' -and
        $_.Actions.Count -eq 1 -and $_.Actions[0].Execute -eq $helper -and !$_.Actions[0].Arguments
    }
    foreach($task in $tasks){
        if($task.State -eq 'Running'){Stop-ScheduledTask -InputObject $task}
        Unregister-ScheduledTask -InputObject $task -Confirm:$false
    }
    exit 0
}
$existing=Get-ScheduledTask -TaskPath '\' |Where-Object TaskName -eq $name
if($existing -and ($existing.Actions.Count -ne 1 -or $existing.Actions[0].Execute -ne $helper -or $existing.Actions[0].Arguments)){throw 'Unexpected task'}
if($Mode -eq 'Disable'){
    if($existing){
        Stop-ScheduledTask -InputObject $existing
        Unregister-ScheduledTask -InputObject $existing -Confirm:$false
    }
    exit 0
}
if(!(Test-Path -LiteralPath $helper -PathType Leaf)){throw 'Missing helper'}
$action=New-ScheduledTaskAction -Execute $helper -WorkingDirectory $PSScriptRoot
$principal=New-ScheduledTaskPrincipal -UserId $user.Name -LogonType Interactive -RunLevel Highest
if(!$principal.UserId){throw 'Task principal resolution failed'}
$settings=New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit ([TimeSpan]::Zero) -MultipleInstances IgnoreNew
Register-ScheduledTask -TaskName $name -Action $action -Principal $principal -Settings $settings -Description 'personalAPO game shortcut only. Exits with the Manager.' -Force |Out-Null
$service=New-Object -ComObject Schedule.Service
$service.Connect()
$task=$service.GetFolder('\').GetTask($name)
$task.SetSecurityDescriptor("D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;GRGX;;;$Sid)",0)
Start-ScheduledTask -TaskName $name
