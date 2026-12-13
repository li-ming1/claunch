# tests/pixels.ps1 — 画面门禁：抓真窗口，比「该变的变了、不该变的没变」。
#
# 为什么是**差分**而不是「墨占比」：这个程序的历史缺陷几乎都是
# 「数据/视图变了，派生画面没跟上」（R63 的五处刷新、R64 的三处收尾漏点、
# R68 的删组不钳侧栏、R59 的键盘不建立悬停）。它们的画面上都表现为
# **同一块区域该变却没变**。所以断言写成「发某个消息前后，某块区域必须变多少」，
# 而不是「某块区域有多少非底色像素」——后者与前者的相关性差，且随主题/主题色/字号
# 抖动（第一版就是这么写的，一次合法的布局变化就让格子区从 13.2% 掉到 4.0%）。
#
# 五条断言，全部用键盘/托盘命令驱动，不猜坐标：
#   0 静止：连抓两帧，全窗差异必须 ≈ 0。——这条是其余三条的前提：
#     两帧无操作都能差 3%，别的阈值就毫无意义。
#   1 悬停换格：VK_RIGHT 两次，每次之后标题区必须变。——R63/R59 的家族。
#   2 换主题：深→浅，全窗必须大改；再切回深，必须回到原样。——绘制/主题整条路。
#   3 清理失效项：悬停在第 0 格时删掉它的目标文件，IDM_SWEEP 之后标题必须换人。
#     ——R64 的 SweepCmd 只落盘不除尾，死条目的名字会留在标题栏，这条会红。
#   4 模态框的键盘闭环：开外观框（唯一能从外部打开的模态框，IDM_THEME_CUSTOM），
#     静止 800ms 必须还在（先证它不会自己跑掉），**回车必须关掉**，再开一次 Esc 也必须关。
#     ——模态骨架靠 RunModal 里的 IsDialogMessage，Tab/Enter/Esc 全从那来；
#     这条路径此前没有任何门禁（属性框只能从格子石键菜单里开，从外面碰不到）。
#
# 以下三颗雷各验过一次（种下去必须红，拿掉必须绿）：
#   1 ← RefreshHoverSpots(oh, og, FALSE)     方向键不复算悬停文字
#   2 ← if (preset != THEME_CUSTOM) return;  预设永不生效
#   3 ← if (removed) SaveConfig();           R64 那个真缺陷（清理只落盘）
#   4 ← if (TRUE || !IsDialogMessageW(...))  模态框不接 IsDialogMessage
#
# 它**抓不到**什么（记下来，别以为它覆盖了）：PrintWindow 会强制整窗重画，
# 所以「状态对、只是没发脏区」这类缺陷在这里是绿的——把 RefreshHoverSpots 里的
# InvalidateTitle() 删掉，全绿。要抓那一半得从屏幕 DC 直接 BitBlt（会吃遮挡），不做。
#
# 真桌面上踩过的两个坑：
#   · 面板「鼠标移出即隐藏」：运行期间人动一下鼠标面板就收走了，PrintWindow 抓到旧帧、
#     所有差异变 0%——所以每步截图前 Show-Panel + Park-Cursor（一开始就是忘这上面，
#     三次里红一次）。
#   · 单实例互斥体是全局名：上一轮没死透的进程会让新起的进程直接退出。
#
# 真机脚本（要能建窗口的桌面会话，和 smoke/soak 同类），不在 CI 的探针名单上：
#   pwsh -File tests/pixels.ps1
#   pwsh -File tests/pixels.ps1 -KeepPng
#
# 别和 docs/canary.ps1 并行跑：两者都读写仓库根的 claunch.exe（canary 会反复重编）。
param([switch]$KeepPng)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class PX {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
    public delegate bool Proc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] public static extern bool EnumWindows(Proc p, IntPtr l);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
[DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
        [DllImport("user32.dll", SetLastError = true)] public static extern IntPtr SendMessageTimeout(IntPtr h, uint m, IntPtr w, IntPtr l, uint flags, uint ms, out IntPtr res);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern uint GetDpiForSystem();
    [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, int f);
}
'@
[PX]::SetThreadDpiAwarenessContext([IntPtr](-4)) | Out-Null
. (Join-Path $PSScriptRoot 'uiquiet.ps1')    # 物理像素：别拿被 125% 缩放糊过的位图

$WM_KEYDOWN = 0x100; $WM_KEYUP = 0x101; $WM_COMMAND = 0x111
$VK_RIGHT = 0x27; $VK_HOME = 0x24; $VK_RETURN = 0x0D; $VK_ESCAPE = 0x1B
$IDM_TRAY_SHOW = 1101; $IDM_SWEEP = 1105; $IDM_THEME_DARK = 1120; $IDM_THEME_LIGHT = 1121
$IDM_THEME_CUSTOM = 1122

$root = Split-Path -Parent $PSScriptRoot
$dir = Join-Path ([IO.Path]::GetTempPath()) "claunch-pixels-$PID"
if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
New-Item -ItemType Directory -Path $dir -Force | Out-Null

function Find-Main($procId, $cls = 'ClaunchLauncherWnd') {
    $script:found = [IntPtr]::Zero
    $null = [PX]::EnumWindows({
            param($h, $l)
            $sb = New-Object System.Text.StringBuilder 64
            if ([PX]::GetClassNameW($h, $sb, 64) -eq 0) { return $true }
            if ($sb.ToString() -ne $cls) { return $true }
            $p = 0
            [PX]::GetWindowThreadProcessId($h, [ref]$p) | Out-Null
            if ($p -eq $procId) { $script:found = $h; return $false }
            return $true
        }, [IntPtr]::Zero)
    return $script:found
}

function Capture($w, $bw, $bh) {
    $bmp = New-Object System.Drawing.Bitmap $bw, $bh
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    # 洋红打底：PrintWindow 没画到的地方会留着它 → “位图与窗口不对齐”变成可数的像素（同 cellpix）。
    $g.Clear([System.Drawing.Color]::FromArgb(255, 255, 0, 254))
    $hdc = $g.GetHdc()
    [PX]::PrintWindow($w, $hdc, 2) | Out-Null      # 2 = PW_RENDERFULLCONTENT
    $g.ReleaseHdc($hdc); $g.Dispose()
    $rect = New-Object System.Drawing.Rectangle 0, 0, $bw, $bh
    $data = $bmp.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly,
                          [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $c = @{ stride = $data.Stride; bytes = (New-Object byte[] ($data.Stride * $bh)) }
    [Runtime.InteropServices.Marshal]::Copy($data.Scan0, $c.bytes, 0, $c.bytes.Length)
    $raw = 0; $tot = 0
    for ($y = 0; $y -lt $bh; $y += 2) {
        $o = $y * $c.stride
        for ($x = 0; $x -lt $bw; $x += 2) {
            $i = $o + $x * 4; $tot++
            if ($c.bytes[$i] -gt 250 -and $c.bytes[$i + 1] -lt 5 -and $c.bytes[$i + 2] -gt 250) { $raw++ }
        }
    }
    $bmp.UnlockBits($data)
    if ($KeepPng) {
        $png = Join-Path ([IO.Path]::GetTempPath()) ("claunch-pixels-{0}.png" -f $script:shotNo++)
        $bmp.Save($png, [System.Drawing.Imaging.ImageFormat]::Png)
        Write-Host "图：$png"
    }
    if ($raw -gt ($tot * 0.02)) {
        Write-Host ("图[未盖全 {0:N1}%]：{1}" -f (100.0 * $raw / $tot), $png)
    }
    $bmp.Dispose()
    return $c
}

# 面板「鼠标移出就隐藏」，而这是真桌面：写脚本的时候人还在动鼠标，
# 一次外部点击就会把面板收走（收走后 InvalidateRect 不产生 WM_PAINT，PrintWindow 抓到的是旧帧，
# 所有差异都变 0%——和「画面真没变」分不开）。所以每步截图前先确认在屏、把光标钉回面板中央。
function Show-Panel($w) {
    Wait-UserIdle      # 人在干活就不动他的屏（见 tests/uiquiet.ps1）
    # IsWindowVisible 对“最小化了”的窗口照样回 true，而 PrintWindow 对最小化的窗口只回一张
    # 纯背景图——那一帧与“画面真没变”在差异比较里长得一模一样（都是 0.00%）：静止断言
    # 会假绿、变化断言会假红（R78 就因此假红过一次）。所以先把窗口恢复出来。
    if ([PX]::IsIconic($w)) {
        [PX]::ShowWindow($w, 9) | Out-Null          # 9 = SW_RESTORE
        Start-Sleep -Milliseconds 250
    }
    if ([PX]::IsWindowVisible($w) -and -not [PX]::IsIconic($w)) { return }
    # 先试「显示但不激活」，不行才回落到命令（会抢一次前台）
    [void](Show-PanelQuiet $w $IDM_TRAY_SHOW)
    if ([PX]::IsWindowVisible($w) -and -not [PX]::IsIconic($w)) { Start-Sleep -Milliseconds 300; return }
    throw '面板中途被藏起来了，而且唤不回来'
}

# 把悬停调到第 n 格：HOME 真的会把悬停拉回 0（claunch.c 的 `if (w == VK_HOME) nc = 0;`），
# 所以必须 HOME + n 次 RIGHT 才会停在第 n 格。只发一次 RIGHT 的话每一步都回到第 1 格，
# 从第 1 步起标题区永远不会变——那条断言以前是“靠拍到旧帧”意外绿的（见 R78）。
function Move-Hover($w, $n) {
    [PX]::PostMessageW($w, $WM_KEYDOWN, [IntPtr]$VK_HOME, [IntPtr]0x01470001) | Out-Null
    [PX]::PostMessageW($w, $WM_KEYUP, [IntPtr]$VK_HOME, [IntPtr]0xC1470001) | Out-Null
    Start-Sleep -Milliseconds 120
    for ($r = 0; $r -lt $n; $r++) {
        [PX]::PostMessageW($w, $WM_KEYDOWN, [IntPtr]$VK_RIGHT, [IntPtr]0x014D0001) | Out-Null
        [PX]::PostMessageW($w, $WM_KEYUP, [IntPtr]$VK_RIGHT, [IntPtr]0xC14D0001) | Out-Null
        Start-Sleep -Milliseconds 80
    }
}

function Park-Cursor($w) {
    $rr = New-Object PX+RECT
    [PX]::GetWindowRect($w, [ref]$rr) | Out-Null
    [PX]::SetCursorPos([int](($rr.L + $rr.R) / 2), [int](($rr.T + $rr.B) / 2)) | Out-Null
}

# 光标位置指纹：分辨「画面真没变」和「有人动了鼠标、悬停被重置」。
# 这是真桌面，跑门禁的时候人还在用这台机器。
function Mouse-Tag {
    $p = New-Object PX+POINT
    [PX]::GetCursorPos([ref]$p) | Out-Null
    return "$($p.X),$($p.Y)"
}

# 稳定的一帧：连抓直到两帧相同（主题切换这种会重建整条 GDI，600ms 可能还在半途）
# -NoPark 只在「断言动作刚发生」那一拍用：Park-Cursor 会 SetCursorPos 造一次 WM_MOUSEMOVE，
# 而鼠标一动 OnMouseMove 就按光标所在格重算悬停——键盘刚建立的悬停会被它清掉，抓回来的
# 帧和动作前完全一样（0.00%），看起来像「画面没跟着键盘变」。R72 就是这么假红了三轮。
# 空帧判别：均匀一整片 = 没拓到内容，不是“没变化”。采样而不是数完整个位图（850×650×4
# 全数一遍要几百毫秒，这里只调当前断言）。
function Frame-Blank($c) {
    $same = 0; $n = 0
    $bw = [int]($c.stride / 4)
    $bh = [int]($c.bytes.Length / $c.stride)
    for ($y = 0; $y -lt $bh; $y += 17) {
        for ($x = 0; $x -lt $bw; $x += 13) {
            $i = $y * $c.stride + $x * 4
            $n++
            if ($c.bytes[$i] -eq $c.bytes[0] -and $c.bytes[$i + 1] -eq $c.bytes[1]) { $same++ }
        }
    }
    return ($n -gt 0 -and ($same / $n) -gt 0.98)
}

function Capture-Stable($w, $bw, $bh, [switch]$NoPark) {
    Show-Panel $w
    if (-not $NoPark) { Park-Cursor $w }
    $prev = Capture $w $bw $bh
    for ($i = 1; $i -lt 6; $i++) {
        Start-Sleep -Milliseconds 200
        $cur = Capture $w $bw $bh
        if ((Frame-Blank $cur) -or (Frame-Blank $prev)) { $prev = $cur; continue }   # 空帧不能当“稳定”
        if ((PixelDiff $prev $cur 0 0 $bw $bh) -lt 0.05) { return $cur }
        $prev = $cur
    }
    if (Frame-Blank $prev) {
        throw '抓图是空帧（窗口最小化或被完全遮挡）：这一帧什么也没量到，不能当中“没变化”'
    }
    return $prev
}

# 窗还吃消息吗？WM_NULL 带 SMTO_ABORTIFHUNG：卡死或线程被阻塞时返回 0。
# 画面「什么都不变」可能是真的没重绘，也可能是进程根本没在跑消息循环——两者必须先分开。
function App-Alive($w) {
    $r = [IntPtr]::Zero
    return ([PX]::SendMessageTimeout($w, 0, [IntPtr]::Zero, [IntPtr]::Zero, 2, 400, [ref]$r) -ne [IntPtr]::Zero)
}

# 两帧在区域内的差异：通道差之和 > 24 记一个不同点（抗 JPEG 式的抖动与色彩量化）
function PixelDiff($a, $b, [int]$x0, [int]$y0, [int]$x1, [int]$y1) {
    # 空帧会让下面的除法返回 $null，而调用处写的是 `-ge 0`/`-ne 0`——
    # [double]$null 是 0，于是「测量坏了」永远表现为「画面没变」或「稳定」。硬拦。
    if ($null -eq $a -or $null -eq $b) { throw 'PixelDiff 收到空帧（抓图失败）' }
    $n = 0; $d = 0
    for ($y = $y0; $y -lt $y1; $y += 2) {
        for ($x = $x0; $x -lt $x1; $x += 2) {
            $o = $y * $a.stride + $x * 4
            $n++
            $dd = [Math]::Abs($a.bytes[$o] - $b.bytes[$o]) +
                  [Math]::Abs($a.bytes[$o + 1] - $b.bytes[$o + 1]) +
                  [Math]::Abs($a.bytes[$o + 2] - $b.bytes[$o + 2])
            if ($dd -gt 24) { $d++ }
        }
    }
    if (!$n) { return 0.0 }
    return 100.0 * $d / $n
}

$fail = @()
$shotNo = 0
$script:sawHidden = $false
# 上一轮遗留的进程会拿着全局单实例互斥体（claunch_single_instance），让新进程起了就退。
# 清的范围是所有**测试实例**（临时目录下的），不只是本脚本自己那个：e2e/smoke 跑完可能留
# 一个在驻留（e2e 有一条就是测驻留），它既抢互斥体，又会自己跳出来抢前台——面板被抢
# 前台后会隐藏，而隐藏窗口的 PrintWindow 只有旧帧，所有差异变 0%（R72 实录）。
# 用户真正在跑的那个不进临时目录，不会被动到。
$tmpRoot = [IO.Path]::GetTempPath()
Get-Process claunch -ErrorAction SilentlyContinue |
    Where-Object { $_.Path -and $_.Path.StartsWith($tmpRoot, 'OrdinalIgnoreCase') } |
    Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 200
$old = New-Object PX+POINT
[PX]::GetCursorPos([ref]$old) | Out-Null
$proc = $null
try {
    Copy-Item (Join-Path $root 'claunch.exe') (Join-Path $dir 'claunch.exe') -Force
    $bat = Join-Path $dir 'mark.bat'
    Set-Content -Path $bat -Value '@echo ok' -Encoding ascii
    # Cell 是格子边长（px），不是格子数量；新起的配置里 96 的间距看着正常
    # 第 0 格指向一个启动时**还存在**的 .bat：开机修剪会跳过它，
    # 等脚本把这个文件删掉，再发 IDM_SWEEP 才是真的“清掉一条”。
    $goneDir = Join-Path $dir 'gone'
    New-Item -ItemType Directory -Path $goneDir -Force | Out-Null
    $gone = Join-Path $goneDir 'gone.bat'
    Set-Content -Path $gone -Value '@echo ok' -Encoding ascii
    $rows = @('[Main]', 'Cell=96', 'Group=0', '[Groups]', 'G0=主组', '[Items]')
    for ($i = 0; $i -lt 12; $i++) {
        $t = if ($i -eq 0) { $gone } else { $bat }
        $rows += "I$i=记号$i|$t|0||"
    }
    [IO.File]::WriteAllText((Join-Path $dir 'claunch.ini'), ($rows -join "`r`n") + "`r`n",
                            [Text.UTF8Encoding]::new($true))

    $proc = Start-Process -FilePath (Join-Path $dir 'claunch.exe') -PassThru
    $w = [IntPtr]::Zero
    for ($t = 0; $t -lt 60 -and $w -eq [IntPtr]::Zero; $t++) {
        Start-Sleep -Milliseconds 100
        $w = Find-Main $proc.Id
    }
    if ($w -eq [IntPtr]::Zero) { throw '主窗没出现（进程起了但没建窗？）' }

    # 幂等地唤出：IDM_TRAY_SHOW 是「显示」，不是 toggle（0x8001 是 toggle，别用）
    for ($t = 0; $t -lt 20; $t++) {
        [PX]::PostMessageW($w, $WM_COMMAND, [IntPtr]$IDM_TRAY_SHOW, [IntPtr]::Zero) | Out-Null
        Start-Sleep -Milliseconds 150
        if ([PX]::IsWindowVisible($w)) { break }
    }
    if (![PX]::IsWindowVisible($w)) { throw '面板唤不出来（IDM_TRAY_SHOW 发了 20 次仍隐藏）' }
    Start-Sleep -Milliseconds 600

    $r = New-Object PX+RECT
    [PX]::GetWindowRect($w, [ref]$r) | Out-Null
    $bw = $r.R - $r.L; $bh = $r.B - $r.T
    # 位图必须是真像素：GetWindowRect 是虚拟化的，PrintWindow 不缩放（同 cellpix 那段说明）。
    $sd = [PX]::GetDpiForSystem(); if ($sd -le 0) { $sd = 96 }
    $wd = [PX]::GetDpiForWindow($w)
    if ($wd -gt 0 -and $wd -ne $sd) {
        $bw = [int][Math]::Round($bw * $wd / $sd); $bh = [int][Math]::Round($bh * $wd / $sd)
    }
    if ($bw -lt 200 -or $bh -lt 200) { throw "窗口尺寸异常：${bw}x${bh}" }

    # 区域边界必须用产品自己的几何，不能拿百分比充数：真值在 120dpi 下是侧栏
    # S_(84)=105、标题 S_(34)=42，而“10% / 5.5%”（=85/35）差 20%——标题区会
    # 把侧栏顶上那格挖进去，悬停名字的变化量被稀释。两个栗子值由不变量 60 跟
    # claunch.c 的 g_sideW / TITLEBAR_H 钉在一起，改产品就该红。
    $kdpi = [PX]::GetDpiForWindow($w); if ($kdpi -le 0) { $kdpi = 96 }
    $sx = [int][Math]::Round(84 * $kdpi / 96)      # g_sideW
    $ty = [int][Math]::Round(34 * $kdpi / 96)      # TITLEBAR_H = S_(34)
    

    $a0 = Capture-Stable $w $bw $bh
    # 一张空图（单色/只有底色和边框）= 窗口不可见，PrintWindow 抓了个空。
    # 那时所有差异都是 0%，会被误读成「画面没变」——直接报错，别让它变成假红。
    $colors = New-Object 'System.Collections.Generic.HashSet[int]'
    for ($y = 0; $y -lt $bh; $y += 17) {
        for ($x = 0; $x -lt $bw; $x += 17) {
            $o = $y * $a0.stride + $x * 4
            [void]$colors.Add([int]$a0.bytes[$o] + 256 * [int]$a0.bytes[$o + 1] + 65536 * [int]$a0.bytes[$o + 2])
        }
    }
    if ($colors.Count -lt 8) { throw "抓到一张空图（只有 $($colors.Count) 种色值）：窗口可能不可见或没画出来" }

    # 0) 静止：同一状态连抓两帧，全窗必须几乎不动
    Start-Sleep -Milliseconds 200
    $a1 = Capture $w $bw $bh
    $dStill = PixelDiff $a0 $a1 0 0 $bw $bh
    Write-Host ("静止差异 {0:N2}%  画面 ${bw}x${bh}" -f $dStill)
    if ($dStill -gt 0.3) { $fail += "两帧无操作画面差 $([Math]::Round($dStill,2))%（> 0.3%：界面自己在动或抓图不稳定，其余阈值无意义）" }

    # 1) 键盘换悬停：两次 VK_RIGHT，每次之后标题区都得变（悬停名字换了）
    #    面板看不见的时候 PrintWindow 给的是旧帧，差异恒为 0——那和「真没变」长得一样。
    #    所以每步先确认在屏，并且看见它掉出去就重来一次（本机同时跑着另一个启动器
    #    CLaunch 4.10，它会抢前台把面板顶掉）
    $prev = $a1
    $dHover = @()
    $hoverClean = 0
    $script:unmeasured = @()
    for ($k = 0; $k -lt 2; $k++) {
        $d = 0; $moved = 0; $clean = $false
        for ($try = 0; $try -lt 3; $try++) {
            Show-Panel $w; Park-Cursor $w
            $before = Capture-Stable $w $bw $bh
            $mt = Mouse-Tag
            Move-Hover $w ($k + 1)
            Start-Sleep -Milliseconds 250
            $cap = Capture-Stable $w $bw $bh -NoPark
            $d = PixelDiff $before $cap $sx 0 $bw $ty
            if ($d -le 0.02 -and (Mouse-Tag) -ne $mt) {
                $moved++
                Write-Host "  (第 $($k+1) 步 try=$try：鼠标被别人动了，悬停被重置，两帧都无悬停——这一帧不算数)"
                continue
            }
            Write-Host ("  [dbg k=$k try=$try] 标题 {0:N2}% 格子 {4:N2}% 全窗 {1:N2}% fg={2} vis={3} alive={5}" -f $d, (PixelDiff $before $cap 0 0 $bw $bh), ([PX]::GetForegroundWindow() -eq $w), [PX]::IsWindowVisible($w), (PixelDiff $before $cap $sx $ty $bw $bh), (App-Alive $w))
            $clean = $true
            if ($d -gt 0.02) { break }
            if (![PX]::IsWindowVisible($w)) {
                # 差异 0 且面板已不在屏上：这一帧不算数，重来
                $script:sawHidden = $true
                Write-Host "  (第 $($k+1) 步：捕捉时面板已隐藏，重试)"
                continue
            }
            break                       # 面板在屏、差异却是 0：先记下，末了重跑这一步再定性
        }
        $dHover += $d
        $hoverClean += $clean
        $prev = $cap
    }
    Write-Host ("悬停换格后标题区差异 {0:N2}% / {1:N2}%" -f $dHover[0], $dHover[1])
    # 标题区只换一个字（“记号0”→“记号1”），实测 2.03%；静止两帧实测 0.00%——阈值 0.02% 留了百倍余量。
    # 某一步为 0 时不要立刻红：那也可能是那一次拍到了旧帧（实测 7 次里有 1 次）。
    # 原样重跑那一步，仍为 0 才是「悬停起来了但标题没跟上」。
    if ($hoverClean -eq 2 -and ($dHover[0] -le 0.02 -or $dHover[1] -le 0.02)) {
        $k = if ($dHover[0] -le 0.02) { 0 } else { 1 }
        for ($rt = 1; $rt -le 2 -and $dHover[$k] -le 0.02; $rt++) {
            Show-Panel $w; Park-Cursor $w
            $before = Capture-Stable $w $bw $bh
            Move-Hover $w ($k + 1)
            Start-Sleep -Milliseconds 250
            $cap = Capture-Stable $w $bw $bh -NoPark
            $dHover[$k] = PixelDiff $before $cap $sx 0 $bw $ty
            $alive = App-Alive $w
            Write-Host ("  第 $($k+1) 步重跑 $rt：标题 {0:N2}% 格子 {1:N2}% fg={2} alive={3}" -f $dHover[$k], (PixelDiff $before $cap $sx $ty $bw $bh), ([PX]::GetForegroundWindow() -eq $w), $alive)
        }
        if ($dHover[$k] -le 0.02 -and -not $alive) {
            # 整窗一像素都没动、而且它不再回 WM_NULL：进程没在跑消息循环（或窗已死）。
            # 这不是「标题没跟上」，是「没测到」——不要报绿，也不要报成产品缺陷。
            $script:unmeasured += '方向键换格（窗不回 WM_NULL，屏上画面冻住）'
        } elseif ($dHover[$k] -le 0.02) {
            $fail += "方向键换格后标题区没变（{0:N2}% / {1:N2}%）：悬停起来了但标题没跟上" -f $dHover[0], $dHover[1]
        }
    } elseif ($hoverClean -lt 2) {
        $script:unmeasured += "方向键换格（{0}/2 步被鼠标干扰）" -f (2 - $hoverClean)
    }

    # 2) 换主题：深→浅必须大改，切回深必须回到原样。
    #    基准要用「停好光标、无悬停」的那一帧：上一段结束时第 1 格还悬停着（键盘设的），
    #    拿它当基准，切回来就只剩「悬停没了」这点差别 2.47%，看着像主题没还原。
    $dark = Capture-Stable $w $bw $bh
    [PX]::PostMessageW($w, $WM_COMMAND, [IntPtr]$IDM_THEME_LIGHT, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 300
    $light = Capture-Stable $w $bw $bh
    $dTheme = PixelDiff $dark $light 0 0 $bw $bh
    [PX]::PostMessageW($w, $WM_COMMAND, [IntPtr]$IDM_THEME_DARK, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 300
    $back = Capture-Stable $w $bw $bh -NoPark
    $dBack = PixelDiff $dark $back 0 0 $bw $bh
    Write-Host ("换浅色差异 {0:N1}%  切回深色后与原来的差异 {1:N2}%" -f $dTheme, $dBack)
    if ($dTheme -lt 20) { $fail += "切浅色后整窗只变了 $([Math]::Round($dTheme,1))%（< 20%：主题没生效或没重绘）" }
    if ($dBack -gt 1.0) { $fail += "深→浅→深之后画面没回到原样（差 $([Math]::Round($dBack,2))% > 1%）" }

    # 3) 清理失效项：先把悬停放到第 0 格（就是要被清掉的那条），再删掉它的目标文件、发 IDM_SWEEP。
    #    标题必须从「记号0」换成别人。——R64 的 SweepCmd 只落盘不除尾，死条目的名字就留在标题栏。
    [PX]::PostMessageW($w, $WM_KEYDOWN, [IntPtr]$VK_HOME, [IntPtr]0x01470001) | Out-Null
    [PX]::PostMessageW($w, $WM_KEYUP, [IntPtr]$VK_HOME, [IntPtr]0xC1470001) | Out-Null
    Start-Sleep -Milliseconds 200
    Remove-Item $gone -Force
    $before = Capture-Stable $w $bw $bh -NoPark   # 悬停是上一行 HOME 建立的，别被 Park-Cursor 清掉
    $mt2 = Mouse-Tag
    [PX]::PostMessageW($w, $WM_COMMAND, [IntPtr]$IDM_SWEEP, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 1800   # 等那条「已清理 N 个」回执过期（FLASH_MS=1200），否则比的是回执不是悬停名
    $after = Capture-Stable $w $bw $bh -NoPark
    $dSweepTitle = PixelDiff $before $after $sx 0 $bw $ty
    $dSweepGrid = PixelDiff $before $after $sx $ty $bw $bh
    Write-Host ("清理悬停格之后 标题区 {0:N2}%  格子区 {1:N1}%" -f $dSweepTitle, $dSweepGrid)
    $sweepClean = (Mouse-Tag) -eq $mt2
    if (-not $sweepClean) { $script:unmeasured += '清理后重绘（鼠标被动了）' }
    elseif ($dSweepTitle -lt 0.1) {
        $fail += "清理掉悬停格之后标题区没变（$([Math]::Round($dSweepTitle,2))%）：死条目的名字还留在标题栏"
    }
    if ($sweepClean -and $dSweepGrid -lt 0.5) {
        $fail += "清理后格子区几乎没变（$([Math]::Round($dSweepGrid,1))%）：条目删了但格子没重绘"
    }

    # 4) 模态框的键盘闭环。先证明「静止也不会自己关」（否则下面的回车关窗是假绿），
    #    再验回车关窗；最后开一次验 Esc 关窗（取消路径不能只剩标题栏 X）
    function Send-Key($hwnd, $vk) {
        [PX]::PostMessageW($hwnd, $WM_KEYDOWN, [IntPtr]$vk, [IntPtr]0x001C0001) | Out-Null
        [PX]::PostMessageW($hwnd, $WM_KEYUP, [IntPtr]$vk, [IntPtr]0xC01C0001) | Out-Null
        Start-Sleep -Milliseconds 400
    }
    [PX]::PostMessageW($w, $WM_COMMAND, [IntPtr]$IDM_THEME_CUSTOM, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 700
    $dlg = Find-Main $proc.Id 'ClaunchDialogWnd'
    if ($dlg -eq [IntPtr]::Zero) {
        $fail += "外观框没打开（WM_COMMAND $IDM_THEME_CUSTOM 无反应）：模态框的入口断了"
    }
    else {
        Start-Sleep -Milliseconds 800
        if (![PX]::IsWindow($dlg)) {
            $fail += "外观框静止 800ms 自己关上了：模态骨架不对（回车那条断言会变成假绿）"
        }
        else {
            Send-Key $dlg $VK_RETURN
            if ([PX]::IsWindow($dlg)) {
                $fail += "外观框里按回车没确认（窗口还在）：模态框的默认按钮没接上"
            }
            Write-Host "模态框：静止 800ms 仍在、回车后关闭"
        }
        # Esc 路径：再开一次（上一个已经关了）
        if (![PX]::IsWindow($dlg)) {
            [PX]::PostMessageW($w, $WM_COMMAND, [IntPtr]$IDM_THEME_CUSTOM, [IntPtr]::Zero) | Out-Null
            Start-Sleep -Milliseconds 700
            $dlg2 = Find-Main $proc.Id 'ClaunchDialogWnd'
            if ($dlg2 -eq [IntPtr]::Zero) {
                $fail += "外观框第二次没打开（上一次关掉后状态没复位）"
            }
            else {
                Send-Key $dlg2 $VK_ESCAPE
                if ([PX]::IsWindow($dlg2)) {
                    $fail += "外观框里按 Esc 没关（窗口还在）：取消路径只剩标题栏 X"
                }
            }
        }
    }
}
catch {
    $fail += "异常：$($_.Exception.Message)"
}
finally {
    [PX]::SetCursorPos($old.X, $old.Y) | Out-Null
    if ($proc -and !$proc.HasExited) {
        $null = $proc.CloseMainWindow()
        if (!$proc.WaitForExit(4000)) { Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue }
    }
    Start-Sleep -Milliseconds 200
    if (!$KeepPng) { Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue }
}

if ($fail) {
    $fail | ForEach-Object { Write-Host "FAIL $_" }
    if ($script:sawHidden) {
        Write-Host "（注意：本轮有捕捉发生在面板已隐藏时。本机同时跑着另一个启动器 CLaunch 4.10，" +
                    "它会抢前台把面板顶掉；已重试三次，仍红则到那台机器上重跑一次确认后再改代码）"
    }
    Write-Host "pixels FAILED: $($fail.Count) 项"
    exit 1
}
if ($script:unmeasured.Count -gt 0) {
    # 这不是绿：鼠标被外部动了，这几条根本没量到。用独立退出码，禁止“静默通过”。
    $script:unmeasured | ForEach-Object { Write-Host "未测量 $_" }
    Write-Host 'pixels INCONCLUSIVE：有断言没量到（鼠标在动），请重跑；不要当成通过'
    exit 2
}
Write-Host 'pixels green: 静止不动、悬停跟手、主题生效、清理后重绘、模态框回车/ Esc'

