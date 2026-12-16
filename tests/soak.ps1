# tests/soak.ps1 — 浸泡/乱序压力：往真面板发几百发「真实可能出现的消息序列」，看它卡不卡、崩不崩、配置会不会坏
#
#   pwsh -File tests/soak.ps1 [-Ops 250] [-Seed 12345]
#
# 为什么要有这个：不变量管「形状」，探针管「纯函数」，e2e 管「一条确定的路径」。剩下没被
# 覆盖的是**组合**——拖动到一半按方向键、滚轮在拖拽中进来、启动中按 ESC、连续 300 次布局
# 变化。读代码看不出这类缺陷，只能发消息看它活不活。
#
# 能力边界（诚实说明，别指望它抓这些）：
#   * 不合成 WM_DROPFILES：HDROP 得由系统分配，伪造的句柄会让 DragQueryFile 直接崩，
#     崩掉的是「测试不真实」而不是程序；拖入文件那条路由 e2e/手工覆盖。
#   * 不打开模态（属性/设置/热键捕获/右键菜单）：模态会接管消息循环，后续消息进的是
#     菜单窗口而不是面板，压力就变成了在测 Win32 菜单。
#   * 只测量「不卡 / 不崩 / 内存与 GDI 不回涨 / 配置仍可读」，不断言画面。
param([int]$Ops = 250, [int]$Seed = 20240601)
$ErrorActionPreference = 'Stop'
$Exe = Join-Path $PSScriptRoot '..\claunch.exe'
if (-not (Test-Path $Exe)) { throw "找不到 $Exe：先跑 pwsh -File build.ps1" }
$created = $false
$probe = [System.Threading.Mutex]::new($false, 'claunch_single_instance', [ref]$created)
$probe.Dispose()
if (-not $created) { throw '同会话已有 claunch 在跑（同名互斥体已被占用），先退出它再测' }

Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class S {
    public delegate bool Proc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] public static extern bool EnumWindows(Proc p, IntPtr l);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern uint GetGuiResources(IntPtr p, int flag);
    [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeoutW(IntPtr h, uint msg, IntPtr w, IntPtr l, uint flags, uint ms, out IntPtr res);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int l, t, r, b; }
    public static IntPtr Find(uint pid, string cls) {
        IntPtr hit = IntPtr.Zero;
        EnumWindows((h, l) => {
            uint p; GetWindowThreadProcessId(h, out p);
            if (p != pid) return true;
            var sb = new StringBuilder(256); GetClassNameW(h, sb, 256);
            if (sb.ToString() == cls) { hit = h; return false; }
            return true;
        }, IntPtr.Zero);
        return hit;
    }
}
'@

$fail = @()
$rand = [Random]::new($Seed)
$dir = Join-Path $env:TEMP ("soak_" + [Guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Path $dir -Force | Out-Null
try {
    $ini = Join-Path $dir 'claunch.ini'
    $mark = Join-Path $dir 'mark.txt'
    $bat = Join-Path $dir 'mark.bat'
    Set-Content -Path $bat -Value ('@echo hit >> "' + $mark + '"') -Encoding ascii
    # 两页 12 格：一半格子指向真目标（回车会启动），一条路径必然失效（走修剪），
    # 一条带 | 和 % 的名字（走转义往返）
    $rows = @('[Main]', 'Cell=48', 'Group=0', '[Groups]', 'G0=主组', 'G1=次组', '[Items]')
    for ($i = 0; $i -lt 12; $i++) {
        $t = if ($i -eq 3) { 'C:\__soak_missing__\nope.exe' } else { $bat }
        $nm = if ($i -eq 5) { 'a|b%c' } else { "记号$i" }
        $rows += "I$i=$nm|$t|$($i % 2)||"
    }
    [IO.File]::WriteAllText($ini, ($rows -join "`r`n") + "`r`n", [Text.UTF8Encoding]::new($true))

    $dst = Join-Path $dir 'claunch.exe'
    Copy-Item (Resolve-Path $Exe) $dst
    $p = Start-Process $dst -PassThru
    try {
        $h = [IntPtr]::Zero
        for ($i = 0; $i -lt 40 -and $h -eq [IntPtr]::Zero -and -not $p.HasExited; $i++) {
            Start-Sleep -Milliseconds 250; $h = [S]::Find([uint32]$p.Id, 'ClaunchLauncherWnd')
        }
        if ($h -eq [IntPtr]::Zero) { throw "10 秒内没找到主窗口（rc=$($p.ExitCode)）" }
        $p.Refresh()
        $gdi0 = [S]::GetGuiResources($p.Handle, 0); $usr0 = [S]::GetGuiResources($p.Handle, 1)
        $hnd0 = $p.HandleCount
        $r = New-Object S+RECT; [void][S]::GetWindowRect($h, [ref]$r)

        # 每个 op 是一小串消息（真实操作都是「按下-移动-抬起」这种序列，不是单发）
        $keys = 0x25, 0x26, 0x27, 0x28, 0x24, 0x23, 0x21, 0x22
        $cmds = 1120, 1121, 1105, 1101, 1012, 1013, 1004, 1005, 1006
        $hangs = 0; $dead = 0; $storm = 0
        for ($n = 0; $n -lt $Ops -and -not $p.HasExited; $n++) {
            $roll = $rand.Next(100)
            if ($roll -lt 30) {                        # 方向键 / 翻页（建立悬停、换页）
                $k = $keys[$rand.Next($keys.Length)]
                [void][S]::PostMessageW($h, 0x0100, [IntPtr]$k, [IntPtr]0x001C0001)
                [void][S]::PostMessageW($h, 0x0101, [IntPtr]$k, [IntPtr]0xC01C0001)
                $storm++
            } elseif ($roll -lt 45) {                  # 回车：启动悬停格（真起进程）
                [void][S]::PostMessageW($h, 0x0100, [IntPtr]0x0D, [IntPtr]0x401C0001)
                [void][S]::PostMessageW($h, 0x0101, [IntPtr]0x0D, [IntPtr]0xC01C0001)
                $storm++
            } elseif ($roll -lt 55) {                  # ESC / Ctrl+Z / Ctrl+Y
                $k = @(0x1B, 0x5A, 0x59)[$rand.Next(3)]
                $flags = if ($k -eq 0x1B) { 0x001C0001 } else { 0x401C0001 }
                [void][S]::PostMessageW($h, 0x0100, [IntPtr]$k, [IntPtr]$flags)
                [void][S]::PostMessageW($h, 0x0101, [IntPtr]$k, [IntPtr]($flags -bor 0xC0000000))
                $storm++
            } elseif ($roll -lt 78) {                  # 左键拖：按下-移动三发-抬起（拖动排序/互换/清格那条链）
                $x0 = $r.l + $rand.Next(20, 340); $y0 = $r.t + $rand.Next(20, 300)
                [void][S]::PostMessageW($h, 0x0201, [IntPtr]1, [IntPtr](($y0 -shl 16) -bor $x0))
                for ($m = 0; $m -lt 3; $m++) {
                    $x1 = $r.l + $rand.Next(20, 340); $y1 = $r.t + $rand.Next(20, 300)
                    [void][S]::PostMessageW($h, 0x0200, [IntPtr]1, [IntPtr](($y1 -shl 16) -bor $x1))
                    Start-Sleep -Milliseconds 5
                }
                [void][S]::PostMessageW($h, 0x0202, [IntPtr]0, [IntPtr](($y1 -shl 16) -bor $x1))
                $storm++
            } elseif ($roll -lt 84) {                  # 滚轮（含钩子转发的 WM_APP_WHEEL 那条路）
                $d = if ($rand.Next(2)) { 120 } else { -120 }
                [void][S]::PostMessageW($h, 0x020A, [IntPtr](($d -band 0xFFFF) -shl 16), [IntPtr]0)
                [void][S]::PostMessageW($h, 0x8003, [IntPtr](($d -band 0xFFFF) -shl 16), [IntPtr]0)
                $storm++
            } elseif ($roll -lt 94) {                  # 菜单命令（主题/清理/撤销/重做/插格/删格/清格）
                [void][S]::PostMessageW($h, 0x0111, [IntPtr]$cmds[$rand.Next($cmds.Length)], [IntPtr]::Zero)
                $storm++
            } else {                                   # 改尺寸 / 预热点 / 唤醒
                $w = $rand.Next(420, 900); $ht = $rand.Next(300, 720)
                [void][S]::SetWindowPos($h, [IntPtr]::Zero, $r.l, $r.t, $w, $ht, 0x0014)
                [void][S]::PostMessageW($h, 0x8007, [IntPtr]$rand.Next(-3, 15), [IntPtr]::Zero)   # WM_APP_PRELOAD（故意带越界下标）
                [void][S]::PostMessageW($h, 0x8001, [IntPtr]::Zero, [IntPtr]::Zero)               # WM_APP_WAKE
                # 钩子线程转发过来的三种消息，wParam/lParam 都是坐标：故意带越界值与 0
                foreach ($m in 0x8005, 0x8006, 0x8008) {
                    $v = if ($rand.Next(2)) { [IntPtr]::Zero } else { [IntPtr]$rand.Next(-100, 4000) }
                    [void][S]::PostMessageW($h, $m, $v, $v)
                }
                $storm++
            }
            if ($n % 10 -eq 0) {                       # 每 10 发确认一次还活着且没卡住
                $res = [IntPtr]::Zero
                if ($p.HasExited) { $dead = $n; break }
                $ok = [S]::SendMessageTimeoutW($h, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero, 2, 1500, [ref]$res)
                if ($ok -eq [IntPtr]::Zero) { $hangs++ }
            }
        }
        if ($p.HasExited) { $fail += "第 $dead 发消息后进程没了（rc=$($p.ExitCode)）：看 claunch_crash.txt" }

        $hits = if (Test-Path $mark) { @(Get-Content $mark).Count } else { 0 }
        if ($hangs) { $fail += "有 $hangs 次消息在 1.5 秒内没处理完（UI 卡住）" }
        if ($hits -eq 0) { $fail += '整个压力过程一次都没启动成功（回车那条路没通，或被去抖全吃了）' }

        # 压力之后键盘必须仍然可用：上面那些拖拽/拖到一半按 ESC 的组合可能把
        # 捕获或拖动状态留在半路，表现就是「面板还在、按键没反应」。
        # 先 ESC 几发清搜索框——压力里按过字母，PostMessage 造不出真 Ctrl，Z/Y
        # 不带修饰键就会当输入法文字掉进 g_filter；带过滤词时回车/方向键的是另一套语义。
        # 再幂等唤出（1101 是“显示”，不是 0x8001 那个 toggle）→ 左键把悬停落到第 0 格
        # → 逐格往右试回车，任意一格能启动就算键盘活着（压力可能已经把条目挪过）
        for ($i = 0; $i -lt 3; $i++) {
            [void][S]::PostMessageW($h, 0x0100, [IntPtr]0x1B, [IntPtr]0x001C0001)
            [void][S]::PostMessageW($h, 0x0101, [IntPtr]0x1B, [IntPtr]0xC01C0001)
            Start-Sleep -Milliseconds 200
        }
        Start-Sleep -Milliseconds 700
        [void][S]::PostMessageW($h, 0x0111, [IntPtr]1101, [IntPtr]::Zero)
        Start-Sleep -Milliseconds 500
        if (-not [S]::IsWindowVisible($h)) { $fail += '压力之后唤不出来（1101 显示命令失效）' }
        [void][S]::PostMessageW($h, 0x0100, [IntPtr]0x25, [IntPtr]0x001C0001)
        Start-Sleep -Milliseconds 200
        $alive = $false
        for ($c = 0; $c -lt 8 -and -not $alive; $c++) {
            [void][S]::PostMessageW($h, 0x0100, [IntPtr]0x0D, [IntPtr]0x401C0001)
            for ($i = 0; $i -lt 15; $i++) {
                Start-Sleep -Milliseconds 100
                if ((@(Get-Content $mark -ErrorAction SilentlyContinue).Count) -gt $hits) { $alive = $true; break }
            }
            [void][S]::PostMessageW($h, 0x0100, [IntPtr]0x27, [IntPtr]0x001C0001)   # VK_RIGHT
            Start-Sleep -Milliseconds 150
        }
        if (-not $alive) { $fail += '压力之后前 8 格逐个回车都不启动：面板残在拖拽/菜单状态里' }

        # 正常退出（走 WM_DESTROY → OnDestroy → SaveConfig）。句柄计数要在退出前采：进程没了读出来是 0
        $gdi1 = [S]::GetGuiResources($p.Handle, 0); $usr1 = [S]::GetGuiResources($p.Handle, 1)
        $hnd1 = $p.HandleCount
        [void][S]::PostMessageW($h, 0x0111, [IntPtr]1010, [IntPtr]::Zero)
        if (-not $p.WaitForExit(6000)) { $p.Kill(); [void]$p.WaitForExit(3000); $fail += '退出命令发出 6 秒没退（收尾路径卡住）' }
        if ($gdi1 -gt $gdi0 + 20) { $fail += "GDI 句柄从 $gdi0 回涨到 $gdi1（$storm 发消息）" }
        if ($usr1 -gt $usr0 + 20) { $fail += "USER 句柄从 $usr0 回涨到 $usr1" }
        if ($hnd1 -gt $hnd0 + 60) { $fail += "内核句柄 $hnd0→$hnd1（每发泄漏就说明有句柄没关）" }

        # 配置得仍是完整可读的一份：BOM、每条五字段、末行带 CRLF
        $raw = [IO.File]::ReadAllBytes($ini)
        $txt = [Text.Encoding]::UTF8.GetString($raw)
        if ($raw.Length -lt 3 -or $raw[0] -ne 0xEF -or $raw[1] -ne 0xBB -or $raw[2] -ne 0xBF) {
            $fail += '配置丢了 BOM（下次读入会被当成 ANSI）'
        }
        if (-not $txt.EndsWith("`r`n")) { $fail += '配置末行没写完（原子写失败了？）' }
        $il = @($txt -split "`r`n" | Where-Object { $_ -match '^I\d+=' })
        $nl = @($il | Where-Object { ($_.ToCharArray() | Where-Object { $_ -eq '|' }).Count -ne 4 })
        if ($nl.Count) { $fail += "有 $($nl.Count) 条条目行字段数不是 5：$($nl[0])" }
        if ($il.Count -lt 8) { $fail += "条目从 12 条掉到 $($il.Count) 条（乱序操作把条目吃掉了）" }

        # 再起一次：写出来的配置必须能被自己读回去
        $p2 = Start-Process $dst -PassThru
        $h2 = [IntPtr]::Zero
        for ($i = 0; $i -lt 40 -and $h2 -eq [IntPtr]::Zero -and -not $p2.HasExited; $i++) {
            Start-Sleep -Milliseconds 250; $h2 = [S]::Find([uint32]$p2.Id, 'ClaunchLauncherWnd')
        }
        if ($h2 -eq [IntPtr]::Zero) { $fail += "压力后重开起不来（配置读坏了，rc=$($p2.ExitCode)）" }
        [void][S]::PostMessageW($h2, 0x0111, [IntPtr]1010, [IntPtr]::Zero)
        if (-not $p2.WaitForExit(6000)) { $p2.Kill(); [void]$p2.WaitForExit(3000) }
        ""
        "浸泡：$Ops 发（种子 $Seed）/ 启动 $hits 次 / GDI $gdi0→$gdi1 / USER $usr0→$usr1 / 句柄 $hnd0→$hnd1"
    } finally {
        if ($p -and -not $p.HasExited) { $p.Kill(); [void]$p.WaitForExit(3000) }
    }
} finally {
    Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
}
if ($fail.Count) { $fail | ForEach-Object { "FAIL: $_" }; exit 1 }
"soak green: 不卡 / 不崩 / 句柄不回涨 / 配置可读回"
