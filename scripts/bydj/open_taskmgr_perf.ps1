Start-Sleep -Seconds 5
$cfgDir = Join-Path $env:LOCALAPPDATA 'Microsoft\Windows\TaskManager'
if (!(Test-Path $cfgDir)) { New-Item -Path $cfgDir -ItemType Directory -Force | Out-Null }
Copy-Item -Force "$env:ProgramFiles\StartAllBack\settings.json" (Join-Path $cfgDir 'settings.json')

$proc = Start-Process "$env:WinDir\System32\Taskmgr.exe" -PassThru

Add-Type @"
using System;
using System.Runtime.InteropServices;
public class WinRect {
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr hWnd, IntPtr hWndInsertAfter, int X, int Y, int cx, int cy, uint uFlags);
    [DllImport("user32.dll")] public static extern int GetSystemMetrics(int nIndex);
}
"@

$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 50; $i++) {
    Start-Sleep -Milliseconds 200
    $p = Get-Process -Name Taskmgr -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
    if ($p) {
        $hwnd = $p.MainWindowHandle
        break
    }
}

if ($hwnd -ne [IntPtr]::Zero) {
    Start-Sleep -Milliseconds 500
    $sw = [WinRect]::GetSystemMetrics(0)
    $sh = [WinRect]::GetSystemMetrics(1)
    $w = 1383
    $h = 870
    $x = [Math]::Max(0, [int](($sw - $w) / 2))
    $y = [Math]::Max(0, [int](($sh - $h) / 2))
    [WinRect]::ShowWindow($hwnd, 1) | Out-Null
    [WinRect]::SetWindowPos($hwnd, [IntPtr]::Zero, $x, $y, $w, $h, 0x0040) | Out-Null
}