# Generic button-masher: posts random keys to the windows of the given processes (unfocused, like the probes), so
# any screen moves on (menus, board turns, minigames) without reading the screen. Default keys: A (X key) three times as
# often as each arrow, and - (Backspace) to start minigames from their instructions screen; + and B are left out because
# they open the pause menu and can leave online play.
# The games need SWR_INPUT_UNFOCUSED=1 (the probes set it).
#   powershell -File _work/mash.ps1 -Ids 1234,5678 [-Seconds 600] [-Every 700] [-Keys "58,58,58,25,26,27,28,08"]
param([Parameter(Mandatory=$true)][int[]]$Ids, [int]$Seconds = 600, [int]$Every = 700, [string]$Keys = "58,58,58,25,26,27,28,08")
Add-Type @"
using System; using System.Runtime.InteropServices;
public class MW { [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
                  [DllImport("user32.dll")] public static extern uint MapVirtualKey(uint c, uint t); }
"@
$vks = @($Keys.Split(',') | ForEach-Object { [Convert]::ToInt32($_.Trim(), 16) })
$end = (Get-Date).AddSeconds($Seconds); $n = 0
while ((Get-Date) -lt $end) {
  $alive = 0
  foreach ($id in $Ids) {
    $p = Get-Process -Id $id -ErrorAction SilentlyContinue; if (-not $p -or $p.MainWindowHandle -eq 0) { continue }
    $alive++; $v = $vks | Get-Random; $sc = [MW]::MapVirtualKey($v, 0)
    [MW]::PostMessage($p.MainWindowHandle, 0x100, [IntPtr]$v, [IntPtr](1 -bor ($sc -shl 16))) | Out-Null
    Start-Sleep -Milliseconds 150   # held long enough for the game to see it
    [MW]::PostMessage($p.MainWindowHandle, 0x101, [IntPtr]$v, [IntPtr]([int64]0xC0000001 -bor ($sc -shl 16))) | Out-Null; $n++ }
  if ($alive -eq 0) { break }
  Start-Sleep -Milliseconds $Every }
Write-Output "mash: $n keys sent"
