# tests/cellpix.ps1 — 格子画面与条目的对应关系（"画出来的" == "内存里的"）
#
#   pwsh -File tests/cellpix.ps1 [-Keep]
#
# 为什么另起一个：pixels.ps1 的五条断言都是「某块区域变了/没变」，没有一条问过
# 「第 k 格画的是不是第 k 个条目」。`journey.ps1` 证明磁盘上的数据对，但它闭着眼睛——
# 一个字都没画错也能全绿。
#
# 第 13 格固定放一条，保证增量对比始终使用网格。前 12 格从空位开始逐个填入，
# d(k) = PixelDiff(填入 k 条, 基线 0 条)，应当近似 k : 1 的直线。另测真正的空组引导。
# 只画第一格 → d(2)==d(1) 立刻红；12 格共用一个图标 → 相同路径与不同路径两张图一样 → 红。
#
# 不碰你的鼠标和焦点（规矩见 tests/uiquiet.ps1）：
#   · 等到 1.5 秒没输入才动手；等不到就报「不碰屏幕」，不抢
#   · 只显示不激活（SW_SHOWNOACTIVATE），拍完立刻隐藏，全程不调 SetCursorPos
param([switch]$Keep)
$ErrorActionPreference = 'Stop'

$fail = @()
$root = Split-Path -Parent $PSScriptRoot
$exe = Join-Path $root 'claunch.exe'
if (-not (Test-Path $exe)) { throw "找不到 $exe：先跑 pwsh -File build.ps1" }

# 同一互斥体只能有一个实例，残留会让新进程把消息转交出去就退出（全绿但什么也没做）
$created = $false
$probe = [System.Threading.Mutex]::new($false, 'claunch_single_instance', [ref]$created)
$probe.Dispose()
if (-not $created) { throw '同会话已有 claunch 在跑，先退出它再测' }

Add-Type -AssemblyName System.Drawing
Add-Type -TypeDefinition @'
using System; using System.Text; using System.Runtime.InteropServices;
public static class CX {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
    public delegate bool Proc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] public static extern bool EnumWindows(Proc p, IntPtr l);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeout(IntPtr h, uint m, IntPtr w, IntPtr l, uint flags, uint ms, out IntPtr res);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern uint GetDpiForSystem();
    [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, int f);
}
'@
[CX]::SetThreadDpiAwarenessContext([IntPtr](-4)) | Out-Null      # 物理像素，别拿被缩放过糊过的位图
. (Join-Path $PSScriptRoot 'uiquiet.ps1')

$WM_COMMAND = 0x111; $IDM_EXIT = 1010

$dir = Join-Path ([IO.Path]::GetTempPath()) ('claunch-cellpix-' + $PID)
if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
New-Item -ItemType Directory -Path $dir -Force | Out-Null
Copy-Item $exe (Join-Path $dir 'claunch.exe') -Force
$iniPath = Join-Path $dir 'claunch.ini'

function Find-Main([int]$procId) {
    $script:found = [IntPtr]::Zero
    $null = [CX]::EnumWindows({
            param($h, $l)
            $sb = New-Object System.Text.StringBuilder 64
            if ([CX]::GetClassNameW($h, $sb, 64) -eq 0) { return $true }
            if ($sb.ToString() -ne 'ClaunchLauncherWnd') { return $true }
            $p = 0; [CX]::GetWindowThreadProcessId($h, [ref]$p) | Out-Null
            if ($p -eq $procId) { $script:found = $h; return $false }
            return $true
        }, [IntPtr]::Zero)
    return $script:found
}

function Capture($w, $bw, $bh, $name) {
    # 空位高亮和标题提示会给基线多算约一格。同步通知测试窗口鼠标移出，不移动实际光标。
    $result = [IntPtr]::Zero
    if ([CX]::SendMessageTimeout($w, 0x02A3, [IntPtr]::Zero, [IntPtr]::Zero, 2, 1000, [ref]$result) -eq [IntPtr]::Zero) {
        throw "$name 截图前窗口未响应 WM_MOUSELEAVE"
    }
    $bmp = New-Object System.Drawing.Bitmap $bw, $bh
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    # 先用一个不可能出现的洋红打底：PrintWindow 不画的地方会留着它。
    # 这样“位图比窗口大/小”“窗口被缩放”都会变成可数的像素，而不是静默的 0.00%。
    $g.Clear([System.Drawing.Color]::FromArgb(255, 255, 0, 254))
    $hdc = $g.GetHdc()
    [CX]::PrintWindow($w, $hdc, 2) | Out-Null         # PW_RENDERFULLCONTENT
    $g.ReleaseHdc($hdc); $g.Dispose()
    if ($Keep) { $bmp.Save((Join-Path $dir "$name.png"), [Drawing.Imaging.ImageFormat]::Png) }
    $rect = New-Object System.Drawing.Rectangle 0, 0, $bw, $bh
    $data = $bmp.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly,
                          [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $c = @{ stride = $data.Stride; bytes = (New-Object byte[] ($data.Stride * $bh)) }
    [Runtime.InteropServices.Marshal]::Copy($data.Scan0, $c.bytes, 0, $c.bytes.Length)
    $bmp.UnlockBits($data); $bmp.Dispose()
    $raw = 0; $tot = 0
    for ($y = 0; $y -lt $bh; $y += 2) {
        $o = $y * $c.stride
        for ($x = 0; $x -lt $bw; $x += 2) {
            $i = $o + $x * 4; $tot++
            if ($c.bytes[$i] -gt 250 -and $c.bytes[$i + 1] -lt 5 -and $c.bytes[$i + 2] -gt 250) { $raw++ }
        }
    }
    if ($raw -gt ($tot * 0.02)) {
        throw ("画面只覆盖 {0:N1}%：PrintWindow 没画满位图（位图比窗口大/小，或缩放变了）" -f (100.0 - 100.0 * $raw / $tot))
    }
    return $c
}

# 差异像素占比（%）。单通道差 >8 才算不同，压掉抗锯齿噪声。
function PixelDiff($a, $b) {
    $n = 0; $tot = 0
    $h = $a.bytes.Length / $a.stride
    for ($y = 0; $y -lt $h; $y += 2) {
        $o = $y * $a.stride
        for ($x = 0; $x -lt $a.stride; $x += 8) {
            $tot++
            if ([Math]::Abs([int]$a.bytes[$o + $x] - [int]$b.bytes[$o + $x]) -gt 8 -or
                [Math]::Abs([int]$a.bytes[$o + $x + 1] - [int]$b.bytes[$o + $x + 1]) -gt 8) { $n++ }
        }
    }
    if ($tot -eq 0) { return 0 }
    return 100.0 * $n / $tot
}

# 一张只有底色的图（离屏 / 没画出来时的样子）。少于 8 种色值 = 没量到，别当成「画面没变」。
function Frame-Blank($c) {
    $set = New-Object 'System.Collections.Generic.HashSet[int]'
    for ($y = 0; $y -lt $c.bytes.Length / $c.stride; $y += 13) {
        $o = $y * $c.stride
        for ($x = 0; $x -lt $c.stride; $x += 52) {
            [void]$set.Add([int]$c.bytes[$o + $x] + 256 * [int]$c.bytes[$o + $x + 1] + 65536 * [int]$c.bytes[$o + $x + 2])
        }
    }
    return ($set.Count -lt 8)
}

# 默认深色主题下，网格线和背景都很暗。分别检查中央三条带，任一行漏画都能发现。
function Check-Guide($shot, $width, $height, $dpi) {
    $scale = $dpi / 96
    $cx = [int](($width + 84 * $scale) / 2)
    $cy = [int](($height + 34 * $scale) / 2)
    foreach ($offset in -44, 0, 42) {
        $middle = $cy + [int]($offset * $scale)
        $visible = 0
        for ($y = $middle - 10; $y -le $middle + 10; $y++) {
            for ($x = $cx - 60; $x -lt $cx + 60; $x++) {
                if ($shot.bytes[$y * $shot.stride + $x * 4 + 1] -gt 100) { $visible++ }
            }
        }
        if ($visible -lt 40) { throw "空组引导缺失，中心偏移 $offset 处仅 $visible 个可见像素" }
    }
}

# 一趟完整旅程：写配置 → 启动 → 唤出 → 截图 → 菜单退出 → 等它退干净。
function Invoke-Scene([string[]]$paths, [switch]$EmptyGroup) {
    Wait-UserIdle                       # 人在干活就不动屏幕
    $rows = @('[Main]', 'Cell=96', 'Group=0', '[Groups]', 'G0=主组', '[Items]')
    for ($i = 0; $i -lt $paths.Count; $i++) { $rows += "I$i=格子$i|$($paths[$i])|0||" }
    if (!$EmptyGroup) {
        for ($i = $paths.Count; $i -lt 12; $i++) { $rows += "I$i=||0||" }
        $rows += "I12=固定项|$same|0||"
    }
    [IO.File]::WriteAllText($iniPath, ($rows -join "`r`n") + "`r`n", [Text.UTF8Encoding]::new($true))

    $p = Start-Process -FilePath (Join-Path $dir 'claunch.exe') -PassThru
    $w = [IntPtr]::Zero
    for ($t = 0; $t -lt 60 -and $w -eq [IntPtr]::Zero; $t++) { Start-Sleep -Milliseconds 100; $w = Find-Main $p.Id }
    if ($w -eq [IntPtr]::Zero) { throw '主窗没出现（进程起了但没建窗？）' }

    # 只显示不激活：不抢前台也不改 Z 序。拍完就藏。
    Show-Quiet $w
    Start-Sleep -Milliseconds 600
    if (-not [CX]::IsWindowVisible($w) -or [CX]::IsIconic($w)) { throw '面板叫不出来（SW_SHOWNOACTIVATE 之后仍不可见）' }

    $r = New-Object CX+RECT
    [CX]::GetWindowRect($w, [ref]$r) | Out-Null
    # GetWindowRect 对不自知 DPI 的进程是虚拟化的（125% 屏上 800 真宽只报 640），而
    # PrintWindow 按真像素画、不缩放（实测内容包围盒 799x599）。位图按虚拟尺寸建就会把
    # 右/下各 20% 静默截掉，而比例断言照样绿。换回真像素。
    $bw = $r.R - $r.L; $bh = $r.B - $r.T
    $sd = [CX]::GetDpiForSystem(); if ($sd -le 0) { $sd = 96 }
    $wd = [CX]::GetDpiForWindow($w)
    if ($wd -gt 0 -and $wd -ne $sd) {
        $bw = [int][Math]::Round($bw * $wd / $sd); $bh = [int][Math]::Round($bh * $wd / $sd)
    }
    $name = if ($EmptyGroup) { 'empty' } else { "grid-$($paths.Count)" }
    $shot = Capture $w $bw $bh $name
    Hide-Quiet $w
    if (Frame-Blank $shot) { throw '抓到一张空图：窗口不可见或没画出来' }

    [CX]::PostMessageW($w, $WM_COMMAND, [IntPtr]$IDM_EXIT, [IntPtr]::Zero) | Out-Null
    if (-not $p.WaitForExit(15000)) { $p.Kill(); throw '菜单退出超时' }
    if ($EmptyGroup) { Check-Guide $shot $bw $bh $wd }
    Start-Sleep -Milliseconds 200
    return @{ w = $bw; h = $bh; shot = $shot }
}

$old = New-Object CX+POINT
[CX]::GetCursorPos([ref]$old) | Out-Null        # 只为最后确认：本脚本一次都不 SetCursorPos
try {
    $same = Join-Path $env:SystemRoot 'System32\notepad.exe'
    $diff3 = @('cmd.exe', 'notepad.exe', 'kernel32.dll' |
        ForEach-Object { Join-Path $env:SystemRoot "System32\$_" } | Where-Object { Test-Path $_ })
    if (-not (Test-Path $same)) { throw "缺素材 $same" }
    if ($diff3.Count -lt 3) { throw "找不够三个不同图标当素材（实得 $($diff3.Count)）" }
    $diff3 = @($diff3 | Select-Object -First 3)

    Write-Host '空组引导'
    $null = Invoke-Scene @() -EmptyGroup
    Write-Host '网格基线：前 12 格均为空位'
    $s0 = Invoke-Scene @()
    Write-Host '  1 条 / 2 条 / 3 条（同一个文件）'
    $s1 = Invoke-Scene @($same)
    $s2 = Invoke-Scene @($same, $same)
    $s3 = Invoke-Scene @($same, $same, $same)
    Write-Host '  3 条不同图标：正序 / 倒序'
    $sabc = Invoke-Scene $diff3
    $scba = Invoke-Scene @($diff3[2], $diff3[1], $diff3[0])
    Write-Host '  同样的 3 条再来一次（量噪底）'
    $s3b = Invoke-Scene @($same, $same, $same)
    Write-Host '  12 条（跨行、排满一屏）'
    $s12 = Invoke-Scene (@($same) * 12)

    foreach ($s in @($s1, $s2, $s3, $sabc, $scba)) {
        if ($s.w -ne $s0.w -or $s.h -ne $s0.h) { $fail += "窗口尺寸不一致（$($s0.w)x$($s0.h) vs $($s.w)x$($s.h)）：占比不可比" }
    }

    $d1 = PixelDiff $s0.shot $s1.shot
    $d2 = PixelDiff $s0.shot $s2.shot
    $d3 = PixelDiff $s0.shot $s3.shot
    $noise = PixelDiff $s3.shot $s3b.shot
    Write-Host ("与网格基线的差异：1 条 {0:N3}%  2 条 {1:N3}%  3 条 {2:N3}%   同配置重跑噪底 {3:N3}%" -f $d1, $d2, $d3, $noise)

    # 噪底：同一份配置跑两次必须几乎一模一样。做不到就说明抓图不可复现，
    # 上面那几个百分比全是噪声，后面的阈值一条都不值钱。
    if ($noise -gt 0.05) {
        $fail += "同配置两跑差 $([Math]::Round($noise,3))%（> 0.05%）：抓图不可复现，本脚本的阈值无意义"
    }

    # ① 每多一条，画面多出的内容量应当一样多（同一文件的同一个图标）
    if ($d1 -lt 0.05) { $fail += "1 条与网格基线只差 $([Math]::Round($d1,3))%：条目根本没画出来" }
    if ([Math]::Abs($d2 - 2 * $d1) -gt 0.12 * (2 * $d1)) {
        $fail += "2 条应当是 1 条的 2 倍（实得 $([Math]::Round($d2,3))% vs $([Math]::Round(2*$d1,3))%）：某一格没画或重复画"
    }
    if ([Math]::Abs($d3 - 3 * $d1) -gt 0.18 * (3 * $d1)) {
        $fail += "3 条应当是 1 条的 3 倍（实得 $([Math]::Round($d3,3))% vs $([Math]::Round(3*$d1,3))%）"
    }

    # ② 三格同一图标 vs 三格不同图标：总量相近，画面必须不同（证明每格按各自条目的图标画）
    $dab = PixelDiff $sabc.shot $scba.shot
    $dSame = PixelDiff $s3.shot $sabc.shot
    Write-Host ("正序 vs 倒序 {0:N3}%   同图标三格 vs 不同图标三格 {1:N3}%" -f $dab, $dSame)
    if ($dSame -lt 0.05) { $fail += "三格全同一文件与三格全不同文件画面差异只有 $([Math]::Round($dSame,3))%（< 0.05%）：所有格子共用同一个图标" }

    # ③ 把三条顺序倒过来：内容总量不变，但画面必须变（位置承载了顺序）
    if ($dab -lt 0.05) { $fail += "倒序与正序画面差异只有 $([Math]::Round($dab,3))%（< 0.05%）：画的时候没看条目顺序" }

    # ④ 排满 12 格：超出一屏的格子本来就不该画（要滚上去才看得见），所以不能要求线性。
    #    能要求的是「多行都画了」：一行装 ~7 格，只画第一行的话隐含格数会在 7 附近。
    $d12 = PixelDiff $s0.shot $s12.shot
    $cells = $d12 / $d1
    Write-Host ("12 条 {0:N3}%   隐含画了 {1:N2} 格（一行约 7 格；只画第一行的话会是 7 附近）" -f $d12, $cells)
    if ($cells -lt 8.5) {
        $fail += "12 条只隐含画出 $([Math]::Round($cells,2)) 格：跨行时没继续画（只画了第一行？）"
    }
}
finally {
    $now = New-Object CX+POINT
    [CX]::GetCursorPos([ref]$now) | Out-Null
    if ($now.X -ne $old.X -or $now.Y -ne $old.Y) {
        Write-Host "  注意：鼠标从 $($old.X),$($old.Y) 变成了 $($now.X),$($now.Y)（本脚本没动它，是你的操作）" -ForegroundColor Yellow
    }
    Get-Process claunch -ErrorAction SilentlyContinue |
        Where-Object { $_.Path -eq (Join-Path $dir 'claunch.exe') } |
        Stop-Process -Force -ErrorAction SilentlyContinue
    if ($Keep) { Write-Host "  保留现场：$dir" } else { Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue }
}

if ($fail.Count) {
    Write-Host ''
    foreach ($f in $fail) { Write-Host "FAIL: $f" -ForegroundColor Red }
    Write-Host '!!! cellpix FAILED' -ForegroundColor Red
    exit 1
}
Write-Host 'PASS cellpix: 条目数→内容量线性 / 每格用自己的图标 / 顺序影响画面' -ForegroundColor Green
