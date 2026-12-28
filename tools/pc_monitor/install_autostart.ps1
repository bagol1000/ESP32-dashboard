<#
.SYNOPSIS
  Registers Finboard PC Monitor Agent as a hidden background task starting at Windows logon.
.EXAMPLE
  .\install_autostart.ps1 -BoardHost 192.168.0.37
.EXAMPLE
  .\install_autostart.ps1 -BoardHost finboard.local -ApiKey "YOUR_32_CHAR_TOKEN" -Elevated
#>
param(
  [string]$BoardHost = "finboard.local",
  [string]$ApiKey = "",
  [string]$PcName = "",
  [switch]$Elevated
)

$ErrorActionPreference = "Stop"
$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
$script = Join-Path $dir "finboard_pc_agent.py"
$cfgPath = Join-Path $dir "config.json"

# Locate pythonw.exe (runs completely hidden without a console window)
$pyCmd = Get-Command pythonw.exe -ErrorAction SilentlyContinue
if (-not $pyCmd) {
  $py = Get-Command python.exe -ErrorAction Stop
  $candidate = Join-Path (Split-Path -Parent $py.Source) "pythonw.exe"
  if (Test-Path $candidate) { $pythonw = $candidate } else { $pythonw = $py.Source }
} else {
  $pythonw = $pyCmd.Source
}

# Create or update local config.json (gitignored)
$cfg = @{
  host = $BoardHost
  api_key = $ApiKey
  pc_name = $PcName
  ping_host = "1.1.1.1"
  interval_sec = 1.0
  lhm_url = "http://127.0.0.1:8085/data.json"
}
$cfg | ConvertTo-Json -Depth 4 | Set-Content -Encoding UTF8 $cfgPath
Write-Host "Saved local config -> $cfgPath"

$taskName = "FinboardPCMonitor"
$action = New-ScheduledTaskAction -Execute $pythonw -Argument "`"$script`" --config `"$cfgPath`"" -WorkingDirectory $dir
$trigger = New-ScheduledTaskTrigger -AtLogOn -User $env:USERNAME
$settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -RestartCount 3 -RestartInterval (New-TimeSpan -Minutes 1) -ExecutionTimeLimit ([TimeSpan]::Zero)

if ($Elevated) {
  $principal = New-ScheduledTaskPrincipal -UserId $env:USERNAME -LogonType Interactive -RunLevel Highest
} else {
  $principal = New-ScheduledTaskPrincipal -UserId $env:USERNAME -LogonType Interactive -RunLevel Limited
}

Register-ScheduledTask -TaskName $taskName -Action $action -Trigger $trigger -Settings $settings -Principal $principal -Force | Out-Null
Start-ScheduledTask -TaskName $taskName
Write-Host "Scheduled task '$taskName' registered and started in background ($pythonw)."
