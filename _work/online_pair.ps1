# Two-player online test on one PC: the game in this folder hosts (online=1, online_host empty) and a second copy in
# another folder joins it (online_host=127.0.0.1, its own online_user, ca.der in <exe>_online). Both run in background
# mode through online_probe.ps1 -Continue, the second one -Delay seconds later. Prints the host's matchmaking lines.
#   powershell -File _work/online_pair.ps1 -Second <folder of the second copy> [-After 300] [-Delay 20] [-Show]
# -Show: still background mode, but both windows visible side by side on the secondary monitor, never focused.
# -Play: once the host puts both players in a room, mash.ps1 presses random keys in both games, so the party goes on.
param([Parameter(Mandatory=$true)][string]$Second, [int]$After = 300, [int]$Delay = 20, [switch]$Foreground, [switch]$Show, [switch]$Play)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$name = "SuperMarioPartyJamboree"
Get-Process $name -ErrorAction SilentlyContinue | Stop-Process -Force; Get-Process $name -ErrorAction SilentlyContinue | Wait-Process -Timeout 20 -ErrorAction SilentlyContinue   # the copy below needs the old games gone
Copy-Item (Join-Path $root "$name.exe"), (Join-Path $root "${name}_code.dll") $Second -Force
$probe = Join-Path $PSScriptRoot "online_probe.ps1"
$hostOut = Join-Path $PSScriptRoot "shots\pair_host.txt"; $guestOut = Join-Path $PSScriptRoot "shots\pair_guest.txt"
New-Item -ItemType Directory -Force (Split-Path $hostOut) | Out-Null
$fg = @(); if ($Foreground) { $fg = @("-Foreground") }
$spot = @("", "")
if ($Show) { Add-Type -AssemblyName System.Windows.Forms
  $m = [System.Windows.Forms.Screen]::AllScreens | Sort-Object Primary | Select-Object -First 1; $b = $m.WorkingArea; $w = [int]($b.Width / 2); $hh = [int]($w * 9 / 16)
  $spot = @("$($b.X),$($b.Y),$w,$hh", "$($b.X + $w),$($b.Y),$w,$hh") }
$env:SWR_SHOW_AT = $spot[0]
$h = Start-Process powershell -ArgumentList (@("-NoProfile","-File",$probe,"-After",$After,"-Continue") + $fg) -RedirectStandardOutput $hostOut -WindowStyle Hidden -PassThru
Start-Sleep -Seconds $Delay
$env:SWR_SHOW_AT = $spot[1]
$g = Start-Process powershell -ArgumentList (@("-NoProfile","-File",$probe,"-Exe",(Join-Path $Second "$name.exe"),"-After",($After - $Delay),"-Continue","-NoKill") + $fg) -RedirectStandardOutput $guestOut -WindowStyle Hidden -PassThru
if ($Play) {
  $hostLog = Join-Path $root "$name.log"; $t1 = Get-Date
  while (-not $h.HasExited -and -not (Select-String -Path $hostLog -Pattern "matchmaking put 2 player" -Quiet -ErrorAction SilentlyContinue)) { Start-Sleep -Seconds 1 }
  if (-not $h.HasExited) { $ids = @(Get-Process $name -ErrorAction SilentlyContinue | ForEach-Object Id)
    Write-Output "both players in a room: mashing keys in $($ids.Count) games"
    & (Join-Path $PSScriptRoot "mash.ps1") -Ids $ids -Seconds ($After - $Delay - ((Get-Date) - $t1).TotalSeconds) } }
$h.WaitForExit(); $g.WaitForExit(); Remove-Item Env:SWR_SHOW_AT -ErrorAction SilentlyContinue
Write-Output "== host"; Get-Content $hostOut | Select-Object -Last 4
Write-Output "== guest"; Get-Content $guestOut | Select-Object -Last 4
Write-Output "== host server"
Select-String -Path (Join-Path $root "$name.log") -Pattern 'online: (matchmaking|room|ticket|grpc .*not impl|.*joined|.*put)|svcBreak|FATAL' |
  Where-Object { $_.Line -notmatch 'ticket request' } | Select-Object -Last 40 | ForEach-Object { $_.Line }
Write-Output "== guest log"
Select-String -Path (Join-Path $Second "$name.log") -Pattern 'online:|svcBreak|FATAL' |
  Where-Object { $_.Line -notmatch 'NAT check|internet request|id token' } | Select-Object -Last 15 | ForEach-Object { $_.Line }
