<#
.SYNOPSIS
  Stops and removes the Finboard PC Monitor background autostart task from Windows Task Scheduler.
#>
$taskName = "FinboardPCMonitor"
Stop-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue
Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction SilentlyContinue
Write-Host "Removed scheduled task '$taskName'."
