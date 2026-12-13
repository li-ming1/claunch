# tests/uiquiet.ps1 — 「别动我的屏幕」：真机门禁共用的三条规矩
#
#   在脚本里： . (Join-Path $PSScriptRoot 'uiquiet.ps1')
#
# 为什么要有这个文件：早几轮的画面门禁会 SetCursorPos 把鼠标拽走、用 IDM_TRAY_SHOW
# 抢前台，人还在打字就跳出一个大窗口。测的是对的，代价是抢了用户的电脑。
#
# 三条规矩：
#   1) 不等用户空闲就不动屏幕（GetLastInputInfo：1.5 秒没输入才动手，最多等 30 秒）
#   2) 只显示不激活（SW_SHOWNOACTIVATE），拍完立刻 SW_HIDE
#   3) 本文件里**没有** SetCursorPos——凡是靠移动物理鼠标才能测的东西，
#      要么改成发 WM_MOUSEMOVE 消息，要么就别进门禁。

Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
public static class UIQ {
    [StructLayout(LayoutKind.Sequential)] public struct LASTINPUTINFO { public uint cbSize; public uint dwTime; }
    [DllImport("user32.dll")] public static extern bool GetLastInputInfo(ref LASTINPUTINFO p);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    // 自开机以来「最后一次用户输入」距今多少毫秒（TickCount 回绕用 uint 相减，溢出一次也是对的）
    public static uint IdleMs() {
        var i = new LASTINPUTINFO(); i.cbSize = (uint)Marshal.SizeOf(i);
        if (!GetLastInputInfo(ref i)) return uint.MaxValue;
        return (uint)Environment.TickCount - i.dwTime;
    }
}
'@

$script:UIQ_IDLE_MS = 1500

# 等到用户空闲再动屏幕。等不到就 **exit 2**（不是 throw）：
# 门禁的结局有三种——绿、红、没量到。用异常抛出来的话，调用方（e2e/pixels/cellpix）
# 会以 rc=1 结束，和“真缺陷”长得一模一样：gate.ps1 会当成失败停在那里，
# 而实际上一个字节都没测错。exit 2 是约定俗成的“未测量”（pixels.ps1 的未测量也是 2）。
# exit 会把调用方的 finally 跑完（已实测），临时目录不会漏。
# 默认只等 30 秒：人正在忙就让开，别把机器卡在这里。$env:UIQ_WAIT_SEC 可调大
# （自己人格不能算“空闲”，所以长跑时要等一个真停顿——但不要让等待变成一个隐形的超时红）
function Wait-UserIdle([int]$IdleMs = $script:UIQ_IDLE_MS,
                       [int]$TimeoutSec = $(if ($env:UIQ_WAIT_SEC) { [int]$env:UIQ_WAIT_SEC } else { 30 })) {
    $deadline = [DateTime]::UtcNow.AddSeconds($TimeoutSec)
    while ([DateTime]::UtcNow -lt $deadline) {
        if ([UIQ]::IdleMs() -ge $IdleMs) { return }
        Start-Sleep -Milliseconds 200
    }
    Write-Host "未测量：你正在用电脑（$TimeoutSec 秒内没有 $($IdleMs)ms 空闲）——这轮不碰屏幕，稍后重跑" -ForegroundColor Yellow
    exit 2
}

# 只显示、不激活、不动 Z 序。SW_SHOWNOACTIVATE=4，SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE
function Show-Quiet([IntPtr]$w) {
    [UIQ]::ShowWindow($w, 4) | Out-Null
    [UIQ]::SetWindowPos($w, [IntPtr]::Zero, 0, 0, 0, 0, 0x0017) | Out-Null
}

# SW_HIDE=0
function Hide-Quiet([IntPtr]$w) { [UIQ]::ShowWindow($w, 0) | Out-Null }

# 唤出面板：先试「显示但不激活」。窗口本来就靠前台活着的话这一步会被隐藏事件打回，
# 那就回落到命令 ID（会抢一次前台）——回落到就是回落到，返回值说清楚。
# 返回 $true = 全程没抢焦点；$false = 用过回落。
function Show-PanelQuiet([IntPtr]$w, [int]$Cmd = 1101) {
    Show-Quiet $w
    Start-Sleep -Milliseconds 250
    if ([UIQ]::IsWindowVisible($w)) { return $true }
    [UIQ]::PostMessageW($w, 0x111, [IntPtr]$Cmd, [IntPtr]::Zero) | Out-Null
    for ($i = 0; $i -lt 20; $i++) {
        Start-Sleep -Milliseconds 150
        if ([UIQ]::IsWindowVisible($w)) { return $false }
    }
    return $false
}
