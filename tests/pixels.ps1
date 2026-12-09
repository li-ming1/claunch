# tests/pixels.ps1 — 画面门禁：抓真窗口，比「该变的变了、不该变的没变」。
#
# 为什么是**差分**而不是「墨占比」：这个程序的历史缺陷几乎都是
# 「数据/视图变了，派生画面没跟上」（R63 的五处刷新、R64 的三处收尾漏点、
# R68 的删组不钳侧栏、R59 的键盘不建立悬停）。它们的画面上都表现为
# **同一块区域该变却没变**。所以断言写成「发某个消息前后，某块区域必须变多少」，
# 而不是「某块区域有多少非底色像素」——后者与前者的相关性差，且随主题/主题色/字号
# 抖动（第一版就是这么写的，一次合法的布局变化就让格子区从 13.2% 掉到 4.0%）。
#
# 四条断言，全部用键盘/托盘命令驱动，不猜坐标：
#   0 静止：连抓两帧，全窗差异必须 ≈ 0。——这条是其余三条的前提：
#     两帧无操作都能差 3%，别的阈值就毫无意义。
#   1 悬停换格：VK_RIGHT 两次，每次之后标题区必须变。——R63/R59 的家族。
#   2 换主题：深→浅，全窗必须大改；再切回深，必须回到原样。——绘制/主题整条路。
#   3 清理失效项：悬停在第 0 格时删掉它的目标文件，IDM_SWEEP 之后标题必须换人。
#     ——R64 的 SweepCmd 只落盘不除尾，死条目的名字会留在标题栏，这条会红。
#
# 以下三颗雷各验过一次（种下去必须红，拿掉必须绿）：
#   1 ← RefreshHoverSpots(oh, og, FALSE)     方向键不复算悬停文字
#   2 ← if (preset != THEME_CUSTOM) return;  预设永不生效
#   3 ← if (removed) SaveConfig();           R64 那个真缺陷（清理只落盘）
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
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, int f);
}
'@
[PX]::SetThreadDpiAwarenessContext([IntPtr](-4)) | Out-Null    # 物理像素：别拿被 125% 缩放糊过的位图

$WM_KEYDOWN = 0x100; $WM_KEYUP = 0x101; $WM_COMMAND = 0x111
$VK_RIGHT = 0x27; $VK_HOME = 0x24
$IDM_TRAY_SHOW = 1101; $IDM_SWEEP = 1105; $IDM_THEME_DARK = 1120; $IDM_THEME_LIGHT = 1121

$root = Split-Path -Parent $PSScriptRoot
$dir = Join-Path ([IO.Path]::GetTempPath()) "claunch-pixels-$PID"
if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
New-Item -ItemType Directory -Path $dir -Force | Out-Null

function Find-Main($procId) {
    $null = [PX]::EnumWindows({
            param($h, $l)
            $sb = New-Object System.Text.StringBuilder 64
            if ([PX]::GetClassNameW($h, $sb, 64) -eq 0) { return $true }
            if ($sb.ToString() -ne 'ClaunchLauncherWnd') { return $true }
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
    $hdc = $g.GetHdc()
    [PX]::PrintWindow($w, $hdc, 2) | Out-Null      # 2 = PW_RENDERFULLCONTENT
    $g.ReleaseHdc($hdc); $g.Dispose()
    $rect = New-Object System.Drawing.Rectangle 0, 0, $bw, $bh
    $data = $bmp.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly,
                          [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $c = @{ stride = $data.Stride; bytes = (New-Object byte[] ($data.Stride * $bh)) }
    [Runtime.InteropServices.Marshal]::Copy($data.Scan0, $c.bytes, 0, $c.bytes.Length)
    $bmp.UnlockBits($data)
    if ($KeepPng) {
        $png = Join-Path ([IO.Path]::GetTempPath()) ("claunch-pixels-{0}.png" -f $script:shotNo++)
        $bmp.Save($png, [System.Drawing.Imaging.ImageFormat]::Png)
        Write-Host "图：$png"
    }
    $bmp.Dispose()
    return $c
}

# 面板「鼠标移出就隐藏」，而这是真桌面：写脚本的时候人还在动鼠标，
# 一次外部点击就会把面板收走（收走后 InvalidateRect 不产生 WM_PAINT，PrintWindow 抓到的是旧帧，
# 所有差异都变 0%——和「画面真没变」分不开）。所以每步截图前先确认在屏、把光标钉回面板中央。
function Show-Panel($w) {
    if ([PX]::IsWindowVisible($w)) { return }
    for ($t = 0; $t -lt 20; $t++) {
        [PX]::PostMessageW($w, $WM_COMMAND, [IntPtr]$IDM_TRAY_SHOW, [IntPtr]::Zero) | Out-Null
        Start-Sleep -Milliseconds 150
        if ([PX]::IsWindowVisible($w)) { Start-Sleep -Milliseconds 300; return }
    }
    throw '面板中途被藏起来了，而且唤不回来'
}

function Park-Cursor($w) {
    $rr = New-Object PX+RECT
    [PX]::GetWindowRect($w, [ref]$rr) | Out-Null
    [PX]::SetCursorPos([int](($rr.L + $rr.R) / 2), [int](($rr.T + $rr.B) / 2)) | Out-Null
}

# 稳定的一帧：连抓直到两帧相同（主题切换这种会重建整条 GDI，600ms 可能还在半途）
function Capture-Stable($w, $bw, $bh, $tries = 6) {
    Show-Panel $w
    Park-Cursor $w
    $prev = Capture $w $bw $bh
    for ($i = 1; $i -lt $tries; $i++) {
        Start-Sleep -Milliseconds 200
        $cur = Capture $w $bw $bh
        if ((PixelDiff $prev $cur 0 0 $bw $bh) -lt 0.05) { return $cur }
        $prev = $cur
    }
    return $prev
}

# 两帧在区域内的差异：通道差之和 > 24 记一个不同点（抗 JPEG 式的抖动与色彩量化）
function PixelDiff($a, $b, [int]$x0, [int]$y0, [int]$x1, [int]$y1) {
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
# 上一轮遗留的进程会拿着全局单实例互斥体（claunch_single_instance），让新进程起了就退。
# 只清本脚本自己临时目录里的那种，不动用户正在跑的实例。
Get-Process claunch -ErrorAction SilentlyContinue |
    Where-Object { $_.Path -and $_.Path -like '*claunch-pixels-*' } |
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
    if ($bw -lt 200 -or $bh -lt 200) { throw "窗口尺寸异常：${bw}x${bh}" }

    # 区域按本面板的固定比例切：侧栏 10% 宽、标题 5.5% 高（850x650 时正好是 85/35）
    # 侧栏取内边：紧贴交界的那几像素是两块底色的过渡，不该算进侧栏
    $sx = [int]($bw * 0.10); $ty = [int]($bh * 0.055)
    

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
    $prev = $a1
    $dHover = @()
    for ($k = 0; $k -lt 2; $k++) {
        [PX]::PostMessageW($w, $WM_KEYDOWN, [IntPtr]$VK_RIGHT, [IntPtr]0x014D0001) | Out-Null
        [PX]::PostMessageW($w, $WM_KEYUP, [IntPtr]$VK_RIGHT, [IntPtr]0xC14D0001) | Out-Null
        Start-Sleep -Milliseconds 250
        $cap = Capture-Stable $w $bw $bh
        $dHover += (PixelDiff $prev $cap $sx 0 $bw $ty)
        $prev = $cap
    }
    Write-Host ("悬停换格后标题区差异 {0:N2}% / {1:N2}%" -f $dHover[0], $dHover[1])
    if ($dHover[0] -le 0.2 -or $dHover[1] -le 0.2) {
        $fail += "方向键换格后标题区没变（{0:N2}% / {1:N2}%）：悬停起来了但标题没跟上" -f $dHover[0], $dHover[1]
    }

    # 2) 换主题：深→浅必须大改，切回深必须回到原样
    $dark = $prev
    [PX]::PostMessageW($w, $WM_COMMAND, [IntPtr]$IDM_THEME_LIGHT, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 300
    $light = Capture-Stable $w $bw $bh
    $dTheme = PixelDiff $dark $light 0 0 $bw $bh
    [PX]::PostMessageW($w, $WM_COMMAND, [IntPtr]$IDM_THEME_DARK, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 300
    $back = Capture-Stable $w $bw $bh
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
    $before = Capture-Stable $w $bw $bh
    [PX]::PostMessageW($w, $WM_COMMAND, [IntPtr]$IDM_SWEEP, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 1800   # 等那条「已清理 N 个」回执过期（FLASH_MS=1200），否则比的是回执不是悬停名
    $after = Capture-Stable $w $bw $bh
    $dSweepTitle = PixelDiff $before $after $sx 0 $bw $ty
    $dSweepGrid = PixelDiff $before $after $sx $ty $bw $bh
    Write-Host ("清理悬停格之后 标题区 {0:N2}%  格子区 {1:N1}%" -f $dSweepTitle, $dSweepGrid)
    if ($dSweepTitle -lt 0.1) {
        $fail += "清理掉悬停格之后标题区没变（$([Math]::Round($dSweepTitle,2))%）：死条目的名字还留在标题栏"
    }
    if ($dSweepGrid -lt 0.5) {
        $fail += "清理后格子区几乎没变（$([Math]::Round($dSweepGrid,1))%）：条目删了但格子没重绘"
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
    Write-Host "pixels FAILED: $($fail.Count) 项"
    exit 1
}
Write-Host 'pixels green: 静止不动、悬停跟手、主题生效、清理后重绘'
