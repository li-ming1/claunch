# tests/e2e.ps1 — 端到端：真 exe 读配置 → 走正常退出（WM_DESTROY → OnDestroy → SaveConfig）→ 落盘再核
#
#   pwsh -File tests/e2e.ps1
#
# 为什么要有真二进制测试：`cfgtest` 验的是内存里的 EscField/UnescField 往返，而
# 「用户参数里的 | 会不会被悄悄改写」发生在 读文件 → 内存 → 再写文件 这条链路上，
# 中间还有 LoadConfig 的切字段、SaveConfig 的缓冲与原子替换。`smoke.ps1` 只摸到启动。
#
# 用退出路径而不是杀进程：SaveConfig 只在正常退出时跑，杀进程测不到落盘。
# 命令号 1010 = IDM_EXIT（claunch.c 的 #define），窗口类是 APP_CLASS。
param([string]$Exe = (Join-Path $PSScriptRoot '..\claunch.exe'))
$ErrorActionPreference = 'Stop'
if (-not (Test-Path $Exe)) { throw "找不到 $Exe：先跑 pwsh -File build.ps1" }

$created = $false
$probe = [System.Threading.Mutex]::new($false, 'claunch_single_instance', [ref]$created)
$probe.Dispose()
if (-not $created) { throw '同会话已有 claunch 在跑（同名互斥体已被占用），先退出它再测' }


# 按进程 id + 类名找窗口：不用 FindWindowW——PS 把 $null 传成空串而不是 NULL，
# 会变成「找标题为空的窗口」而永远不着（窗口标题是 APPNAME）
Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class W {
    public delegate bool Proc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] public static extern bool EnumWindows(Proc p, IntPtr l);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h, int id);
    [DllImport("user32.dll")] public static extern IntPtr GetNextDlgTabItem(IntPtr h, IntPtr current, bool previous);
    [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr h);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, string l);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
    // 模态框与设置页是同一个窗口类，靠“里面有没有 EDIT 1000”区分：设置页只有 STATIC/BUTTON
    public static IntPtr FindWith(uint pid, string cls, int editId) {
        IntPtr hit = IntPtr.Zero;
        EnumWindows((h, l) => {
            uint p; GetWindowThreadProcessId(h, out p);
            if (p != pid) return true;
            var sb = new StringBuilder(256); GetClassNameW(h, sb, 256);
            if (sb.ToString() == cls && GetDlgItem(h, editId) != IntPtr.Zero) { hit = h; return false; }
            return true;
        }, IntPtr.Zero);
        return hit;
    }
    public static void SetText(IntPtr h, string s) { SendMessageW(h, 0x000C, IntPtr.Zero, s); }
    public static string Text(IntPtr h) { var sb = new StringBuilder(256); GetWindowTextW(h, sb, 256); return sb.ToString(); }
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsWindowEnabled(IntPtr h);
[DllImport("user32.dll")] public static extern uint GetGuiResources(IntPtr p, int flag);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, int[] r);
    [DllImport("user32.dll")] public static extern int GetSystemMetrics(int i);
    [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
    // 挪自己的窗口不碰用户的鼠标：要测「光标占着面板时按热键」就把面板搬到光标底下。
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern uint GetDpiForSystem();
    // 这里刻意没有 SetCursorPos：真机门禁不许动用户的鼠标（tests/uiquiet.ps1 规矩 3）。
    // 靠真实光标位置才能测的东西（pixels 的自动收起）只留在 pixels.ps1 一处。
    [StructLayout(LayoutKind.Sequential)] struct R { public int l, t, r, b; };
    public static int[] Rect(IntPtr h) {
        var r = new int[4]; GetWindowRect(h, r); return r;
    }
    public static int Count(uint pid, string cls) {
        int n = 0;
        EnumWindows((h, l) => {
            uint p; GetWindowThreadProcessId(h, out p);
            if (p != pid) return true;
            var sb = new StringBuilder(256); GetClassNameW(h, sb, 256);
            if (sb.ToString() == cls) n++;
            return true;
        }, IntPtr.Zero);
        return n;
    }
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

# 起一个实例、等它建好窗口、发退出命令，返回退出耗时（ms）。失败写进 $script:fail
function Open-HotkeyCapture([IntPtr]$settings, [uint32]$processId) {
    if (!$settings -or ![W]::PostMessageW($settings, 0x0111, [IntPtr]3030, [IntPtr]::Zero)) { return [IntPtr]::Zero }
    for ($i = 0; $i -lt 40; $i++) {
        Start-Sleep -Milliseconds 100
        $window = [W]::Find($processId, 'ClaunchCapWnd')
        if ($window -ne [IntPtr]::Zero) { return $window }
    }
    return [IntPtr]::Zero
}

function Invoke-Exit([string]$exe, [string]$tag) {
    $p = Start-Process $exe -PassThru
    try {
        $hwnd = [IntPtr]::Zero
        for ($i = 0; $i -lt 40 -and $hwnd -eq [IntPtr]::Zero -and -not $p.HasExited; $i++) {
            Start-Sleep -Milliseconds 250
            $hwnd = [W]::Find([uint32]$p.Id, 'ClaunchLauncherWnd')
        }
        if ($p.HasExited) { $script:fail += "($tag) 启动后退出 rc=$($p.ExitCode)：看 claunch_crash.txt"; return $null }
        if ($hwnd -eq [IntPtr]::Zero) { $script:fail += "($tag) 10 秒内没找到主窗口（APP_CLASS 改名了？）"; return $null }
        $t = [Diagnostics.Stopwatch]::StartNew()
        [void][W]::PostMessageW($hwnd, 0x0111, [IntPtr]1010, [IntPtr]::Zero)   # WM_COMMAND / IDM_EXIT
        if (-not $p.WaitForExit(8000)) { $script:fail += "($tag) IDM_EXIT 后 8 秒没退出：退出路径卡住"; return $null }
        $t.Stop()
        if ($p.ExitCode -ne 0) { $script:fail += "($tag) 退出码 $($p.ExitCode)（应为 0）" }
        return $t.ElapsedMilliseconds
    } finally {
        if (-not $p.HasExited) { $p.Kill(); [void]$p.WaitForExit(3000) }
    }
}

# 量「冷启动到窗口」与「唤出到可见」，各取 Rounds 遍的最小值（最小值最不受
# 调度噪声干扰）。夹具写成 Items 条真存在的条目：图标提取是唤出路径上唯一会
# 随条目数增长的一项（实测只要一二十毫秒）。返回 @{ cold; show }
function Measure-Wake([string]$exe, [string]$dirIni, [int]$items, [int]$rounds = 3) {
    $sb = [Text.StringBuilder]::new()
    [void]$sb.AppendLine('[Main]');  [void]$sb.AppendLine('Cell=48'); [void]$sb.AppendLine('Group=0')
    [void]$sb.AppendLine('[Groups]'); [void]$sb.AppendLine('G0=主组')
    [void]$sb.AppendLine('[Items]')
    for ($k = 0; $k -lt $items; $k++) { [void]$sb.AppendLine("I$k=项$k|C:\Windows\System32\notepad.exe|0|--$k|") }
    $text = $sb.ToString()

    $cold = @(); $show = @()
    for ($r = 0; $r -lt $rounds; $r++) {
        [IO.File]::WriteAllText($dirIni, $text, [Text.UTF8Encoding]::new($true))
        $t0 = [Diagnostics.Stopwatch]::StartNew()
        $p = Start-Process $exe -PassThru
        try {
            $hwnd = [IntPtr]::Zero
            while ($t0.ElapsedMilliseconds -lt 4000 -and $hwnd -eq [IntPtr]::Zero -and -not $p.HasExited) {
                $hwnd = [W]::Find([uint32]$p.Id, 'ClaunchLauncherWnd')
                if ($hwnd -eq [IntPtr]::Zero) { Start-Sleep -Milliseconds 1 }
            }
            if ($hwnd -eq [IntPtr]::Zero) { $script:fail += '延迟夹具：4 秒内没找到主窗口'; return $null }
            $cold += $t0.ElapsedMilliseconds
            $t1 = [Diagnostics.Stopwatch]::StartNew()
            [void][W]::PostMessageW($hwnd, 0x0111, [IntPtr]1101, [IntPtr]::Zero)   # IDM_TRAY_SHOW
            while ($t1.ElapsedMilliseconds -lt 4000 -and -not [W]::IsWindowVisible($hwnd)) { Start-Sleep -Milliseconds 1 }
            $show += $t1.ElapsedMilliseconds
            [void][W]::PostMessageW($hwnd, 0x0111, [IntPtr]1010, [IntPtr]::Zero)
            if (-not $p.WaitForExit(8000)) { $script:fail += '延迟夹具：IDM_EXIT 后没退出'; return $null }
        } finally {
            if (-not $p.HasExited) { $p.Kill(); [void]$p.WaitForExit(3000) }
        }
    }
    @{ cold = ($cold | Measure-Object -Minimum).Minimum; show = ($show | Measure-Object -Minimum).Minimum }
}

$dir = Join-Path ([IO.Path]::GetTempPath()) ('claunch-e2e-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory $dir | Out-Null
$dst = Join-Path $dir 'claunch.exe'
$ini = Join-Path $dir 'claunch.ini'
# 按小节取值：`[Main] Cell=48`（边长）与 `[Theme] Cell=FF0000`（格子色）同名，不带小节读必错
function Read-IniValue([string]$section, [string]$key) {
    if (!(Test-Path -LiteralPath $ini)) { return $null }
    $text = [IO.File]::ReadAllText($ini, [Text.Encoding]::UTF8)
    $block = [regex]::Match($text, "(?ms)^\[$section\]\r?\n(.*?)(?=^\[|\z)")
    $entry = [regex]::Match($block.Groups[1].Value, "(?m)^$key=(.*?)\r?$")
    if ($entry.Success) { return $entry.Groups[1].Value }
}

function Read-IniNumber([string]$section, [string]$key) {
    $value = Read-IniValue $section $key
    if ($value -match '^-?\d+$') { return [int]$value }
}

function Wait-IniNumber([string]$section, [string]$key, [int]$want) {
    for ($i = 0; $i -lt 24; $i++) {
        if ((Read-IniNumber $section $key) -eq $want) { return $true }
        Start-Sleep -Milliseconds 50
    }
    return $false
}

Copy-Item $Exe $dst
$fail = @()
# 「没量到」：与「绿」「红」并列的第三种结局。光标恰好在面板里时自动移出收起不参与，
# 那条断言才有区分力；不在这里就不装绿，也不为了它去动用户的鼠标。
$undet = @()

# 座标系陷阱（R97）：本进程 DPI 不自知，Windows 会把它看到的窗口矩形按
# 系统 DPI/窗口 DPI 的比例缩回去发过来（实测 125% 屏上 675 真宽被报成 540）。
# GetDpiForWindow 却是**不**虚拟化的。所以任何“尺寸 == S_(n)”的断言必须先换回
# 真像素，否则它量的是自己那把缩水的尺子。比例断言与下界断言天然免疫。
function Phys([int]$v, [IntPtr]$h) {
    $sys = [W]::GetDpiForSystem(); if ($sys -le 0) { $sys = 96 }
    $win = [W]::GetDpiForWindow($h); if ($win -le 0) { return $v }
    return [int][Math]::Round($v * $win / $sys)
}
. (Join-Path $PSScriptRoot 'uiquiet.ps1')
Wait-UserIdle      # 本脚本会唤出真窗口（且为量启动延迟不得不抢一次前台）：人正打字就先等着

try {
    # ---- 场景 1：转义字段的磁盘往返（不变量 27）+ 干净退出 + 原子替换 ----
    # 配置是 UTF-8 + BOM（SaveConfig 写 3 字节 BOM）：夹具必须同编码，否则 RdLine
    # 整行解错会被当成空配置（那正是场景 2 要验的东西）
    $fixture = @(
        '[Groups]'
        'G0=主组'
        '[Items]'
        'I0=带竖线|C:\Windows\System32\cmd.exe|0| /c echo a%7Cb |'
        'I1=带百分号|C:\Windows\System32\cmd.exe|0| /c echo 100%25|'
    ) -join "`r`n"
    [IO.File]::WriteAllText($ini, $fixture + "`r`n", [Text.UTF8Encoding]::new($true))
    # 场景 1 的夹具写的已就是产品会写出的规范形态（转义、编号都对），所以“根本没落盘”
    # 也能把三条往返断言全骗绿——必须另有一条断言直接问“退出时到底写了没”。
    $tWrite = [IO.File]::GetLastWriteTimeUtc($ini)

    $ms = Invoke-Exit $dst '往返'
    if ($ms -and $ms -gt 1500) { $fail += "退出耗时 $ms ms：接近/超过钩子线程 1s 超时" }

    $back = [IO.File]::ReadAllText($ini, [Text.Encoding]::UTF8)
    if (-not ([IO.File]::GetLastWriteTimeUtc($ini) -gt $tWrite)) {
        $fail += '退出时没落盘：ini 的修改时间没动（保存路径断了，或者写了等于没写）'
    }
    if ($back -notmatch [regex]::Escape(' /c echo a%7Cb |')) {
        $fail += '竖线参数没往返：写回的不是 %7C（转义丢了或参数被改写）'
    }
    if ($back -notmatch [regex]::Escape(' /c echo 100%25|')) { $fail += '百分号参数没往返：写回的不是 %25' }
    if (@([regex]::Matches($back, '(?m)^I\d+=')).Count -ne 2) { $fail += '落盘条目数不是 2（读坏了？）' }
    if (-not ($back -match '(?m)^G0=主组')) { $fail += '分组名没往返（编码或字段截断）' }
    if (Test-Path (Join-Path $dir 'claunch.tmp')) { $fail += '留下了 claunch.tmp：原子写没换名成功' }

    # ---- 场景 2：读不懂的配置不许裸覆盖（不变量 29）----
    # 用 UTF-16 存一份（编辑器里选错编码的典型结果）：程序读不出任何分组/条目，
    # 退出时会把默认配置写回去——之前的原文必须留在 claunch.bak 里
    Remove-Item $ini -Force
    $bad = @('[Groups]', 'G0=主组', '[Items]', 'I0=带竖线|C:\Windows\System32\cmd.exe|0| /c echo a%7Cb |') -join "`r`n"
    $badBytes = [Text.Encoding]::Unicode.GetBytes($bad + "`r`n")
    [IO.File]::WriteAllBytes($ini, $badBytes)

    $null = Invoke-Exit $dst '坏配置'
    $bak = Join-Path $dir 'claunch.bak'
    if (-not (Test-Path $bak)) {
        $fail += 'UTF-16 配置被裸覆盖了：没有 claunch.bak（读不懂≠删干净）'
    } elseif (-not ([Convert]::ToBase64String([IO.File]::ReadAllBytes($bak)) -eq [Convert]::ToBase64String($badBytes))) {
        $fail += 'claunch.bak 内容与原始坏配置不一致'
    }
    if (-not ((Get-Content $ini -Raw -Encoding utf8) -match '\[Items\]')) {
        $fail += '坏配置之后 ini 没被写成默认结构（保存路径断了？）'
    }

    # ---- 场景 2b：断号的配置不许连读带丢（序号不是位置契约）----
    # 手改/损坏留下的号缺口（I0,I2,I3 / G0,G2）以前会让 g_nItems 卡住，后面的行
    # 全被 continue 掉：读进半截、既没提示也不留 .bak（g_nItems>0 且 dropped==0），
    # 下次保存就把丢掉的行烧成灰。断言只看“写回去的条目/分组够不够”：
    # 修前 1 条 + 1 组，修后 3 条 + 2 组
    Remove-Item $ini -Force
    $gap = @(
        '[Groups]'
        'G0=甲'
        'G2=乙'
        '[Items]'
        'I0=一号|C:\Windows\System32\cmd.exe|0||'
        'I2=三号|C:\Windows\System32\cmd.exe|0||'
        'I3=四号|C:\Windows\System32\cmd.exe|1||'
    ) -join "`r`n"
    [IO.File]::WriteAllText($ini, $gap + "`r`n", [Text.UTF8Encoding]::new($true))
    $null = Invoke-Exit $dst '断号'
    $back = [IO.File]::ReadAllText($ini, [Text.Encoding]::UTF8)
    $nItem = @([regex]::Matches($back, '(?m)^I\d+=')).Count
    $nGrp = @([regex]::Matches($back, '(?m)^G\d+=')).Count
    if ($nItem -ne 3) { $fail += "断号配置只读回 $nItem/3 条条目（序号缺口吞掉了尾巴）" }
    if ($nGrp -ne 2) { $fail += "断号配置只读回 $nGrp/2 个分组（序号缺口吞掉了尾巴）" }
    foreach ($want in '一号', '三号', '四号', '甲', '乙') {
        if ($back -notmatch [regex]::Escape($want)) { $fail += "断号配置丢了「$want」" }
    }

    # ---- 场景 2c：键盘自己能从零起步 + 连按不重复启动 ----
    # 热键唤出时鼠标常常不在面板上，g_hoverCell 是 -1。方向键分支原来把 c=-1 归一
    # 成 0 后立刻 nc=c-1=-1 撞上越界返回：左/上按了没反应，右/下还会跳过第 0 格，
    # 回车（启动悬停格）因此永远没目标。这里用“启动一次就往标记文件写一行”的
    # .bat 当观测点：唤出 → 按一下左 → 按住回车（10 发自动重复）→ 标记必须正好一行。
    # 修前：锁死一行都没有（箭头白按）；去掉启动去抖后：4 行（400ms 开了 4 次）。
    # Pinned=1：面板「鼠标移出即隐藏」，而测试机的鼠标不一定在谁手上（实测光标自己从
    # 768,154 漂到 1118,314），面板一收走，后发的键就打在收起的面板上——这条曾经忽红忽绿
    Remove-Item $ini -Force
    $mark = Join-Path $dir 'mark.txt'
    $bat = Join-Path $dir 'mark.bat'
    Set-Content -Path $bat -Value ('@echo hit >> "' + $mark + '"') -Encoding ascii
    $kbd = @(
        '[Main]'; 'Cell=48'; 'Group=0'; 'Pinned=1'
        '[Groups]'; 'G0=主组'
        '[Items]'
        ('I0=标记|' + $bat + '|0||')
        ('I1=二号|' + $bat + '|0||')
    ) -join "`r`n"
    [IO.File]::WriteAllText($ini, $kbd + "`r`n", [Text.UTF8Encoding]::new($true))
    $pk = Start-Process $dst -PassThru
    try {
        $hk = [IntPtr]::Zero
        for ($i = 0; $i -lt 40 -and $hk -eq [IntPtr]::Zero -and -not $pk.HasExited; $i++) {
            Start-Sleep -Milliseconds 250
            $hk = [W]::Find([uint32]$pk.Id, 'ClaunchLauncherWnd')
        }
        if ($hk -eq [IntPtr]::Zero) {
            $fail += '(键盘) 10 秒内没找到主窗口'
        } else {
            [void][W]::PostMessageW($hk, 0x0111, [IntPtr]1101, [IntPtr]::Zero)   # IDM_TRAY_SHOW
            Start-Sleep -Milliseconds 600
            # 托盘唤出后没动过鼠标：此刻确实没有悬停格（Pinned=1 已保证面板不会被收走）
            [void][W]::PostMessageW($hk, 0x0100, [IntPtr]0x25, [IntPtr]0x001C0001)   # VK_LEFT
            Start-Sleep -Milliseconds 200
            foreach ($k in 1..10) {                                                  # 首次按下后 9 次自动重复
                $state = if ($k -eq 1) { 0x001C0001 } else { 0x401C0001 }
                [void][W]::PostMessageW($hk, 0x0100, [IntPtr]0x0D, [IntPtr]$state)
                Start-Sleep -Milliseconds 40
            }
            for ($i = 0; $i -lt 100 -and -not (Test-Path $mark); $i++) { Start-Sleep -Milliseconds 100 }
            $hits = if (Test-Path $mark) { @(Get-Content $mark).Count } else { 0 }
            if ($hits -eq 0) { $fail += "无悬停时按一下方向键再回车，什么都没启动（键盘不能从零起步；10 秒后窗口 visible=$([W]::IsWindowVisible($hk))）" }
            elseif ($hits -ne 1) { $fail += "连按回车（10 发/400ms）启动了 $hits 次：同一格没有去抖" }
        }
    } finally {
        if (-not $pk.HasExited) {
            $h = [W]::Find([uint32]$pk.Id, 'ClaunchLauncherWnd')
            if ($h -ne [IntPtr]::Zero) { [void][W]::PostMessageW($h, 0x0111, [IntPtr]1010, [IntPtr]::Zero) }
            if (-not $pk.WaitForExit(4000)) { $pk.Kill(); [void]$pk.WaitForExit(3000) }
        }
    }

    # ---- 场景 2d：手改配置留空的字段不能变成“看不见的东西”----
    # 配置是文本，`G0=` / `N=` 都可能被手改成空。空分组名＝一个看不见的页签，
    # 有路径但空名字＝一格没字的砖（图标还在，悬停文字变成“ · 常用”）。
    # 两者都必须落回可读文字：组名→未命名，条目名→从路径取（cmd.exe → cmd）。
    # 断言看写回来的配置而不看屏幕：这才是用户下次还能改的那份东西
    Remove-Item $ini -Force
    $blank = @(
        '[Main]'; 'Cell=48'; 'Group=0'
        '[Groups]'; 'G0='; 'G1=乙'
        '[Items]'
        'I0=|C:\Windows\System32\cmd.exe|0||'
        'I1=有名字|C:\Windows\System32\cmd.exe|0||'
    ) -join "`r`n"
    [IO.File]::WriteAllText($ini, $blank + "`r`n", [Text.UTF8Encoding]::new($true))
    $null = Invoke-Exit $dst '空字段'
    $g0 = Read-IniValue Groups G0
    if ([string]::IsNullOrWhiteSpace($g0)) { $fail += '空分组名原样存回去了：那是一个看不见的页签' }
    if ((Read-IniValue Items I0) -notmatch '^cmd\|') {
        $fail += '空名字的条目没有从路径取名（仍然是一格没字的砖）'
    }

    # ---- 场景 3：唤出延迟的预算门禁（不是“预热有效”的证明）----
    # 实测（本地 SSD，min/3）：0 条 30ms、96 条同一 exe 47ms、96 条不同 exe 30ms、
    # 2 个虚拟项（此电脑/回收站，每次唤醒都要 SHGetFileInfo）29ms；把
    # WM_APP_PRELOAD 那行删掉重编，96 条唤出仍 46ms——说明图标提取本身只要
    # 一二十毫秒，峰值已经藏在测量噪声里。所以下面这条断言**证明不了**预热有用，
    # 它只守一件事：唤出路径上不得再出现“几十上百毫秒的同步重活”（迁进来的
    # 逐条磁盘/shell 操作就会撞破）。绝对值 2s 只防卡死。
    $w0 = Measure-Wake $dst $ini 0
    $w96 = Measure-Wake $dst $ini 96
    if ($w0 -and $w96) {
        Write-Host ("唤醒延迟（min/3）：0 条 {0}ms + {1}ms 冷启动；96 条 {2}ms + {3}ms 冷启动" -f
                    $w0.show, $w0.cold, $w96.show, $w96.cold)
        if ($w96.show -gt ($w0.show + 250)) {
            $fail += "96 条的唤出比 0 条慢了 $($w96.show - $w0.show)ms：首帧前多了随条目数增长的同步操作"
        }
        if ($w96.show -gt 2000) { $fail += "唤出到可见 $($w96.show)ms：超过 2s" }
    }

    # ---- 场景 4：驻留不泄漏（GDI/USER 对象数不随“显示→隐藏→换主题”增长）----
    # 这类泄漏只会静默变多：几百次唤出后画不出帧、图标变空白，没有哪一步会报错。
    # 每轮真做了三件事：换主题（整套笔/刷重建）、显示（惰性建双缓冲）、Esc 隐藏
    #（释放双缓冲）——GDI 的删除/重建纪律（MakeThemeObjects/ReleaseMemBuffer）
    # 全在这条路径上。允许的抖动很小：实测 120 轮后 GDI +2、USER 0，之后完全持平。
    $fx = Join-Path $dir 'leak.ini'
    $lsb = [Text.StringBuilder]::new()
    [void]$lsb.AppendLine('[Main]');   [void]$lsb.AppendLine('Cell=48'); [void]$lsb.AppendLine('Group=0')
    [void]$lsb.AppendLine('[Groups]'); [void]$lsb.AppendLine('G0=主组');  [void]$lsb.AppendLine('G1=副组')
    [void]$lsb.AppendLine('[Items]')
    for ($k = 0; $k -lt 24; $k++) {
        [void]$lsb.AppendLine("I$k=项$k|C:\Windows\System32\notepad.exe|$($k % 2)|--$k|")
    }
    [IO.File]::WriteAllText($ini, $lsb.ToString(), [Text.UTF8Encoding]::new($true))
    $lp = Start-Process $dst -PassThru
    try {
        $lw = [IntPtr]::Zero
        for ($i = 0; $i -lt 40 -and $lw -eq [IntPtr]::Zero -and -not $lp.HasExited; $i++) {
            Start-Sleep -Milliseconds 250
            $lw = [W]::Find([uint32]$lp.Id, 'ClaunchLauncherWnd')
        }
        if ($lw -eq [IntPtr]::Zero) {
            $fail += '泄漏夹具：10 秒内没找到主窗口'
        } else {
            # 预热（字体/双缓冲/图标缓存的一次性分配 + 首次换主题）之后再取基线
            for ($i = 0; $i -lt 10; $i++) {
                [void][W]::PostMessageW($lw, 0x0111, [IntPtr](1120 + ($i % 2)), [IntPtr]::Zero)
                [void][W]::PostMessageW($lw, 0x0111, [IntPtr]1101, [IntPtr]::Zero)
                Start-Sleep -Milliseconds 60
                [void][W]::PostMessageW($lw, 0x0100, [IntPtr]27, [IntPtr]::Zero)
                Start-Sleep -Milliseconds 120
            }
            $g0 = [W]::GetGuiResources($lp.Handle, 0); $u0 = [W]::GetGuiResources($lp.Handle, 1)
            for ($i = 1; $i -le 40; $i++) {
                [void][W]::PostMessageW($lw, 0x0111, [IntPtr](1120 + ($i % 2)), [IntPtr]::Zero)
                [void][W]::PostMessageW($lw, 0x0111, [IntPtr]1101, [IntPtr]::Zero)
                Start-Sleep -Milliseconds 60
                [void][W]::PostMessageW($lw, 0x0100, [IntPtr]27, [IntPtr]::Zero)
                Start-Sleep -Milliseconds 120
            }
            $g1 = [W]::GetGuiResources($lp.Handle, 0); $u1 = [W]::GetGuiResources($lp.Handle, 1)
            Write-Host ("驻留 40 轮：GDI {0}→{1}，USER {2}→{3}" -f $g0, $g1, $u0, $u1)
            if ($g1 -gt ($g0 + 4)) { $fail += "GDI 对象多出 $($g1 - $g0) 个：显示/隐藏/换主题路径上有没释放的笔刷或 DC" }
            if ($u1 -gt ($u0 + 2)) { $fail += "USER 对象多出 $($u1 - $u0) 个：窗口/菜单/图标句柄没释放" }
            [void][W]::PostMessageW($lw, 0x0111, [IntPtr]1010, [IntPtr]::Zero)   # IDM_EXIT
            $null = $lp.WaitForExit(4000)
            if (-not $lp.HasExited) { $fail += '泄漏夹具：进程没退出' }
        }
    } finally {
        if (-not $lp.HasExited) { $lp.Kill(); [void]$lp.WaitForExit(3000) }
    }

    # ---- 场景 10：配置写不进去时不静默、也不丢改动 ----
    # 两条一起验：①落盘失败时进程照常活着、旧文件原封不动；②失败解除后改动由心跳
    # 自己补写上去。第二条以前从没被测过——「置脏让心跳重试」一直只是注释里的一句话
    $seed = @('[Main]'; 'Cell=48'; 'Group=0'; 'Pinned=1'; '[Groups]'; 'G0=主组'; '[Items]';
              'I0=甲|C:\Windows\System32\cmd.exe|0||') -join "`r`n"
    $seed = $seed + "`r`n"
    Remove-Item $ini -Force -ErrorAction SilentlyContinue
    [IO.File]::WriteAllText($ini, $seed, [Text.UTF8Encoding]::new($true))
    (Get-Item $ini).IsReadOnly = $true            # 等价于 attrib +R：MoveFileEx 替换会被拒
    $rp = Start-Process $dst -PassThru
    try {
        $rw = [IntPtr]::Zero
        for ($i = 0; $i -lt 40 -and $rw -eq [IntPtr]::Zero -and -not $rp.HasExited; $i++) {
            Start-Sleep -Milliseconds 250
            $rw = [W]::Find([uint32]$rp.Id, 'ClaunchLauncherWnd')
        }
        if ($rw -eq [IntPtr]::Zero) {
            $fail += '只读配置：没找到主窗口'
        } else {
            # 先显式唤出：静默启动时面板是隐藏的，而隐藏会停掉心跳定时器（进托盘零轮询）——
            # 不唤出就只能验到「文件没被改」，验不到重试。1101 是「显示」，幂等（0x8001 是 toggle）
            # 种子里的 Pinned=1 保证它不会再被鼠标位置收走，重试才有机会发生
            [void][W]::PostMessageW($rw, 0x0111, [IntPtr]1101, [IntPtr]::Zero)
            Start-Sleep -Milliseconds 600
            [void][W]::PostMessageW($rw, 0x0111, [IntPtr]1121, [IntPtr]::Zero)   # IDM_THEME_LIGHT
            Start-Sleep -Seconds 2
            if ($rp.HasExited) { $fail += '只读配置：一次落盘失败就把进程弄死了' }
            $now = [IO.File]::ReadAllText($ini, [Text.Encoding]::UTF8)
            if ($now -ne $seed) { $fail += '只读配置：文件居然被改了（只读没挡住，这条场景什么也没验到）' }
            Start-Sleep -Milliseconds 1200        # 再等一拍：断言不是“每秒猛敲磁盘”的死循环
            if ([IO.File]::ReadAllText($ini, [Text.Encoding]::UTF8) -ne $seed) {
                $fail += '只读配置：第二轮居然写进去了（只读失效？）'
            }
            (Get-Item $ini).IsReadOnly = $false   # 解除失败：改动应该由心跳自己补上去
            $landed = $false
            for ($i = 0; $i -lt 20 -and -not $landed; $i++) {
                Start-Sleep -Milliseconds 200
                $landed = (Read-IniValue Theme Preset) -eq 'light'
            }
            if (-not $landed) {
                $fail += '只读配置：失败解除后 4 秒内改动没自己落盘（置脏重试是断的，给用户的改动就这么丢了）'
            }
            [void][W]::PostMessageW($rw, 0x0111, [IntPtr]1010, [IntPtr]::Zero)   # IDM_EXIT
            if (-not $rp.WaitForExit(6000)) { $fail += '只读配置：退出卡住' }
        }
    } finally {
        if (-not $rp.HasExited) { $rp.Kill(); [void]$rp.WaitForExit(3000) }
        (Get-Item $ini).IsReadOnly = $false
    }
    # ---- 场景 11：第二个实例不该起来 ----
    # 变异 M2（`CreateMutexW(...)` 换成 `NULL`）曾经让 e2e 全绿——说明「单实例」从没被断言
    # 过。而两个实例真的会各自在托盘里堆图标、各自写同一份 ini。真行为是：第二个进程发现
    # 互斥体已被占用 → 唤醒已有实例 → 立刻退出。所以断言不是「退出码 0」（两版都是 0），
    # 而是「它一刻也没立过自己的窗口」。
    Remove-Item $ini -Force -ErrorAction SilentlyContinue
    $solo = @('[Main]'; 'Cell=48'; 'Group=0'; 'Pinned=1'; '[Groups]'; 'G0=主组'; '[Items]';
              'I0=甲|C:\Windows\System32\cmd.exe|0||') -join "`r`n"
    [IO.File]::WriteAllText($ini, $solo + "`r`n", [Text.UTF8Encoding]::new($true))
    $pa = Start-Process $dst -PassThru
    try {
        $wa = [IntPtr]::Zero
        for ($i = 0; $i -lt 40 -and $wa -eq [IntPtr]::Zero -and -not $pa.HasExited; $i++) {
            Start-Sleep -Milliseconds 250
            $wa = [W]::Find([uint32]$pa.Id, 'ClaunchLauncherWnd')
        }
        if ($wa -eq [IntPtr]::Zero) { $fail += '单实例：头一个实例都没建出窗口' }
        else {
            $pb = Start-Process $dst -PassThru
            $dup = [IntPtr]::Zero
            for ($i = 0; $i -lt 40 -and -not $pb.HasExited; $i++) {
                Start-Sleep -Milliseconds 125
                $dup = [W]::Find([uint32]$pb.Id, 'ClaunchLauncherWnd')
                if ($dup -ne [IntPtr]::Zero) { break }
            }
            if ($dup -ne [IntPtr]::Zero) {
                $fail += '单实例：第二个进程立了自己的面板（一个托盘两个图标、两份都往同一个 ini 写）'
                if (-not $pb.HasExited) { $pb.Kill(); [void]$pb.WaitForExit(3000) }
            } elseif (-not $pb.HasExited) {
                $fail += '单实例：第二个进程既没退出也没建窗（卡在启动里）'
                $pb.Kill(); [void]$pb.WaitForExit(3000)
            }
            if ($pa.HasExited) { $fail += '单实例：来了第二个进程，头一个反而没了' }
        }
        [void][W]::PostMessageW($wa, 0x0111, [IntPtr]1010, [IntPtr]::Zero)   # IDM_EXIT
        if (-not $pa.WaitForExit(6000)) { $fail += '单实例：收尾退出卡住' }
    } finally {
        if (-not $pa.HasExited) { $pa.Kill(); [void]$pa.WaitForExit(3000) }
    }
    # ---- 场景 12：设置页能开、不重开、能关、不漏 GDI ----
    # 通过真实按钮验证默认收起、展开、键盘导航以及收起后重新打开。
    # 开在屏幕外 / 点两次开两页（两页各写同一份 ini）/ 关不掉 / 每次漏一把刷子——
    # 这四种在现有门禁里都看不见。
    Remove-Item $ini -Force -ErrorAction SilentlyContinue
    [IO.File]::WriteAllText($ini, $solo + "`r`n", [Text.UTF8Encoding]::new($true))
    $pg = Start-Process $dst -PassThru
    try {
        $wg = [IntPtr]::Zero
        for ($i = 0; $i -lt 40 -and $wg -eq [IntPtr]::Zero -and -not $pg.HasExited; $i++) {
            Start-Sleep -Milliseconds 250
            $wg = [W]::Find([uint32]$pg.Id, 'ClaunchLauncherWnd')
        }
        if ($wg -eq [IntPtr]::Zero) { $fail += '设置页：主窗都没建出来' }
        else {
            $g0 = [W]::GetGuiResources($pg.Handle, 0)
            [void][W]::PostMessageW($wg, 0x0111, [IntPtr]1101, [IntPtr]::Zero)   # IDM_TRAY_SHOW
            Start-Sleep -Milliseconds 800
            # 第 0 轮是预热：首次开设置页会一次性建下 ~90 个此后不再复用的对象
            # （2 次以后恒定）。是不是泄漏从计数分辨不出来，但它不随开关次数增长，
            # 所以量平稳态才能把「每次漏一把」与「首次一次性建」分开
            for ($k = 0; $k -lt 4; $k++) {
                [void][W]::PostMessageW($wg, 0x0111, [IntPtr]1104, [IntPtr]::Zero)   # IDM_SETTINGS
                $d1 = [IntPtr]::Zero
                for ($i = 0; $i -lt 24 -and $d1 -eq [IntPtr]::Zero; $i++) {
                    Start-Sleep -Milliseconds 125
                    $d1 = [W]::Find([uint32]$pg.Id, 'ClaunchDialogWnd')
                }
                if ($d1 -eq [IntPtr]::Zero) { $fail += '设置页：发了 IDM_SETTINGS 后 3 秒没出现（托盘「设置...」就是这条）'; break }

                # 再点一次不该开第二页：两页各写同一份 ini
                [void][W]::PostMessageW($wg, 0x0111, [IntPtr]1104, [IntPtr]::Zero)
                Start-Sleep -Milliseconds 300
                $n = [W]::Count([uint32]$pg.Id, 'ClaunchDialogWnd')
                if ($n -ne 1) { $fail += "设置页：连点两次开了 $n 页（同一份 ini 有两个写者）" }
                $r = [W]::Rect($d1)
                $dw = Phys ($r[2] - $r[0]) $d1; $dh = Phys ($r[3] - $r[1]) $d1
                if ($dw -lt 400 -or $dh -lt 250) { $fail += "设置页尺寸 ${dw}x${dh} 过小" }
                $sdpi = [W]::GetDpiForWindow($d1)
                if ($sdpi -gt 0) {
                    $swant = [int][Math]::Round(440 * $sdpi / 96)
                    if ([Math]::Abs($dw - $swant) -gt 8) {
                        $fail += "设置页真宽 $dw，${sdpi}dpi 下应为 $swant（S_ 没生效或算错）"
                    }
                }
                $scrW = [W]::GetSystemMetrics(0); $scrH = [W]::GetSystemMetrics(1)
                if ($r[0] -lt 0 -or $r[1] -lt 0 -or $r[2] -gt $scrW -or $r[3] -gt $scrH) {
                    $fail += "设置页开在屏幕外：($($r -join ','))，屏幕 ${scrW}x${scrH}"
                }
                $more = [W]::GetDlgItem($d1, 3050)
                $dock = [W]::GetDlgItem($d1, 3020)
                if (![W]::IsWindowVisible($more) -or [W]::IsWindowVisible($dock)) {
                    $fail += '设置页应默认收起高级选项并显示展开入口'
                } elseif ($k -eq 0) {
                    foreach ($id in 3001,3002,3003,3010,3012,3030,3043,3045,2) {
                        if (![W]::IsWindowVisible([W]::GetDlgItem($d1, $id))) { $fail += "首屏缺少常用控件 $id" }
                    }
                    if ([W]::GetNextDlgTabItem($d1, $more, $false) -eq $dock) { $fail += '收起后仍可 Tab 到贴边选项' }
                    [void][W]::SetWindowPos($d1, [IntPtr]::Zero, $r[0], $scrH - ($r[3] - $r[1]), 0, 0, 0x15)
                    [void][W]::PostMessageW($more, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)
                    for ($i = 0; $i -lt 30 -and ![W]::IsWindowVisible($dock); $i++) { Start-Sleep -Milliseconds 60 }
                    $expanded = [W]::Rect($d1)
                    if ($expanded[3] -gt $scrH -or ($expanded[3] - $expanded[1]) -le ($r[3] - $r[1])) {
                        $fail += '高级设置展开后高度不正确或下沿出屏'
                    }
                    foreach ($id in 3020,3024,3011,3040,3042,2) {
                        $ctrl = [W]::GetDlgItem($d1, $id)
                        $bounds = [W]::Rect($ctrl)
                        if (![W]::IsWindowVisible($ctrl) -or $bounds[3] -gt $expanded[3] -or $bounds[2] -gt $expanded[2]) {
                            $fail += "展开后控件 $id 隐藏或越界"
                        }
                    }
                    if ([W]::GetNextDlgTabItem($d1, $more, $false) -ne $dock) { $fail += '展开后 Tab 未进入高级设置' }
                    [void][W]::PostMessageW($more, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)
                    for ($i = 0; $i -lt 30 -and [W]::IsWindowVisible($dock); $i++) { Start-Sleep -Milliseconds 60 }
                    $closed = [W]::Rect($d1)
                    if ([W]::IsWindowVisible($dock) -or ($closed[3] - $closed[1]) -ne ($r[3] - $r[1])) { $fail += '收起后未恢复首屏' }
                }
                [void][W]::PostMessageW($d1, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)   # WM_CLOSE
                $gone = $false
                for ($i = 0; $i -lt 20 -and -not $gone; $i++) {
                    Start-Sleep -Milliseconds 125
                    $gone = ([W]::Find([uint32]$pg.Id, 'ClaunchDialogWnd') -eq [IntPtr]::Zero)
                }
                if (-not $gone) { $fail += '设置页：WM_CLOSE 后 2.5 秒还开着（再点齿轮就再也开不出来）' }
                if ($k -eq 0) { $g0 = [W]::GetGuiResources($pg.Handle, 0) }   # 预热边界
            }
            $g1 = [W]::GetGuiResources($pg.Handle, 0)
            if ($g1 -gt $g0 + 4) { $fail += "设置页：开关三轮 GDI 从 $g0 涨到 $g1（每次漏一把）" }

            # ---- 热键捕获框：三个窗口类里唯一没被任何测试碰到过的一个。
            # 它是模态的：RunModal 的 GetMessage 循环就卡在设置页那个线程里。
            # 所以 ESC 不销窗不是“一个小 bug”，是**整个消息泵永远出不来**——
            # 托盘还在，但面板、设置页、菜单全都再也不回应。
            [void][W]::PostMessageW($wg, 0x0111, [IntPtr]1101, [IntPtr]::Zero)   # 先把面板叫回来
            Start-Sleep -Milliseconds 400
            [void][W]::PostMessageW($wg, 0x0111, [IntPtr]1104, [IntPtr]::Zero)   # 重开设置页
            $d1 = [IntPtr]::Zero
            for ($i = 0; $i -lt 24 -and $d1 -eq [IntPtr]::Zero; $i++) {
                Start-Sleep -Milliseconds 125
                $d1 = [W]::Find([uint32]$pg.Id, 'ClaunchDialogWnd')
            }
            $iniBefore = [IO.File]::ReadAllText($ini, [Text.Encoding]::UTF8)
            $cap = Open-HotkeyCapture $d1 $pg.Id
            if ($cap -eq [IntPtr]::Zero) {
                $fail += '热键捕获框：点热键行后 4 秒没开（改不了唤醒组合）'
            } else {
                $w2 = Phys (([W]::Rect($cap))[2] - ([W]::Rect($cap))[0]) $cap
                $h2 = Phys (([W]::Rect($cap))[3] - ([W]::Rect($cap))[1]) $cap
                $dpi = [W]::GetDpiForWindow($cap)
                $want = [int](380 * ($dpi / 96))
                if ([Math]::Abs($w2 - $want) -gt 6 -or [Math]::Abs($h2 - [int](132 * ($dpi / 96))) -gt 6) {
                    $fail += "热键捕获框 ${w2}x${h2}，${dpi}dpi 下应为 $want x $([int](132*($dpi/96)))"
                }
                # 点它之后设置页应该被禁用（模态）：发给它的 WM_CLOSE 不该再被处理
                # ESC = 取消，不录用。取消后窗必须消失，否则模态循环永远不返回
                [void][W]::PostMessageW($cap, 0x0100, [IntPtr]27, [IntPtr]::Zero)   # WM_KEYDOWN VK_ESCAPE
                $gone = $false
                for ($i = 0; $i -lt 16 -and -not $gone; $i++) {
                    Start-Sleep -Milliseconds 125
                    $gone = ([W]::Find([uint32]$pg.Id, 'ClaunchCapWnd') -eq [IntPtr]::Zero)
                }
                if (-not $gone) {
                    $fail += '热键捕获框：ESC 之后 2 秒还开着（模态循环出不来，整个泵卡死）'
                }
                if ([IO.File]::ReadAllText($ini, [Text.Encoding]::UTF8) -ne $iniBefore) {
                    $fail += '热键捕获框：按 ESC 取消却写了配置（取消就是取消）'
                }
                # 模态结束后设置页必须能继续用（owner 重新 enabled，循环真的回来了）
                $d2 = [W]::Find([uint32]$pg.Id, 'ClaunchDialogWnd')
                if ($d2 -eq [IntPtr]::Zero) { $fail += '热键捕获框关掉后设置页也没了' }
                else {
                    [void][W]::PostMessageW($d2, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
                    $gone2 = $false
                    for ($i = 0; $i -lt 20 -and -not $gone2; $i++) {
                        Start-Sleep -Milliseconds 125
                        $gone2 = ([W]::Find([uint32]$pg.Id, 'ClaunchDialogWnd') -eq [IntPtr]::Zero)
                    }
                    if (-not $gone2) { $fail += '热键捕获框之后设置页关不掉了（模态没把 owner 还回来）' }
                }
            }

            [void][W]::PostMessageW($wg, 0x0111, [IntPtr]1010, [IntPtr]::Zero)
            if (-not $pg.WaitForExit(6000)) { $fail += '设置页：收尾退出卡住' }
        }
    } finally {
        if (-not $pg.HasExited) { $pg.Kill(); [void]$pg.WaitForExit(3000) }
    }

    # ---- 场景 14：全局热键（用户装就是为了这个，之前零覆盖）----------------------
    # WM_HOTKEY 就是一条消息，PostMessage 就能驱动真实处理器。它的分支不只看“可见与否”：
    # 可见且没在消失 → 收起；否则 → 弹出。另外模态在开时必须被吞掉，否则面板会盖在
    # 设置页之上。三个分支各自要一条初始状态完全不同的断言，否那么自动收起会把雷顶掉。
    Remove-Item $ini -Force -ErrorAction SilentlyContinue
    [IO.File]::WriteAllText($ini, $solo + "`r`n", [Text.UTF8Encoding]::new($true))
    $ph = Start-Process $dst -PassThru
    try {
        $wh = [IntPtr]::Zero
        for ($i = 0; $i -lt 40 -and $wh -eq [IntPtr]::Zero -and -not $ph.HasExited; $i++) {
            Start-Sleep -Milliseconds 250
            $wh = [W]::Find([uint32]$ph.Id, 'ClaunchLauncherWnd')
        }
        if ($wh -eq [IntPtr]::Zero) { $fail += '热键：主窗没出现' }
        else {
            Start-Sleep -Milliseconds 300
            if ([W]::IsWindowVisible($wh)) { $fail += '热键：刚启动就把面板顶出来了' }

            # ① 藏着 → 按一下必须出来
            [void][W]::PostMessageW($wh, 0x0312, [IntPtr]1, [IntPtr]::Zero)      # WM_HOTKEY, HOTKEY_ID=1
            $t1 = [Diagnostics.Stopwatch]::StartNew()
            while ($t1.ElapsedMilliseconds -lt 2500 -and -not [W]::IsWindowVisible($wh)) { Start-Sleep -Milliseconds 10 }
            if (-not [W]::IsWindowVisible($wh)) { $fail += '全局热键：面板藏着时按一下没出来（用户装它就是为这个）' }

            # ② 立刻再按一下必须收起。这里要的是「自动移出不会插手的条件下」——只有真光标在
            #    面板里才能证。以前的做法是把物理光标钉到面板中央（防自动移出收起），代价是把
            #    用户正在用的鼠标拽走；改成反过来把面板搬到光标底下：动的是我们自己的窗口。
            #    光标万一仍在框外（多显示器/虚拟屏），记“没量到”，绝不装绿。
            $pt = New-Object W+POINT
            [void][W]::GetCursorPos([ref]$pt)
            $r0 = [W]::Rect($wh)
            $w0 = $r0[2] - $r0[0]; $h0 = $r0[3] - $r0[1]
            $swp = 0x0001 -bor 0x0004 -bor 0x0010          # NOSIZE | NOZORDER | NOACTIVATE
            [void][W]::SetWindowPos($wh, [IntPtr]::Zero, $pt.x - [int]($w0 / 2), $pt.y - [int]($h0 / 2), 0, 0, $swp)
            Start-Sleep -Milliseconds 120
            $rr = [W]::Rect($wh)
            $inside = ($pt.x -ge $rr[0] -and $pt.x -le $rr[2] -and $pt.y -ge $rr[1] -and $pt.y -le $rr[3])
            if (-not [W]::IsWindowVisible($wh)) {
                $fail += '热键：刚唤出就不可见了，收起那条测不成'
            } elseif (-not $inside) {
                $undet += '热键：面板可见时再按一下收起（光标不在面板里，自动移出会替它回答）'
            } else {
                [void][W]::PostMessageW($wh, 0x0312, [IntPtr]1, [IntPtr]::Zero)
                $t2 = [Diagnostics.Stopwatch]::StartNew()
                while ($t2.ElapsedMilliseconds -lt 1200 -and [W]::IsWindowVisible($wh)) { Start-Sleep -Milliseconds 10 }
                if ([W]::IsWindowVisible($wh)) { $fail += '全局热键：面板可见时再按一下没收起来' }
                # 搬回原位，后面的场景按原几何断言（窗口搬家只是本步的夹具）
                [void][W]::SetWindowPos($wh, [IntPtr]::Zero, $r0[0], $r0[1], 0, 0, $swp)
            }

            # ③ 真模态在开（热键捕获框，走 RunModal）→ 必须吞掉。
            #    注意：设置页是**非模态**的，它开着时热键照样唤出面板是对的，不要拿它当反例。
            [void][W]::PostMessageW($wh, 0x0111, [IntPtr]1104, [IntPtr]::Zero)  # IDM_SETTINGS
            $dh = [IntPtr]::Zero
            for ($i = 0; $i -lt 40 -and $dh -eq [IntPtr]::Zero; $i++) {
                Start-Sleep -Milliseconds 100
                $dh = [W]::Find([uint32]$ph.Id, 'ClaunchDialogWnd')
            }
            $ch = Open-HotkeyCapture $dh $ph.Id
            if ($ch -eq [IntPtr]::Zero) { $fail += '热键：捕获框没开起来，模态那条测不成' }
            else {
                [void][W]::PostMessageW($wh, 0x0312, [IntPtr]1, [IntPtr]::Zero)
                Start-Sleep -Milliseconds 900
                if ([W]::IsWindowVisible($wh)) { $fail += '模态在开时按全局热键：面板还是弹出来了（RunModal 期间该吞掉）' }
                [void][W]::PostMessageW($ch, 0x0100, [IntPtr]0x1B, [IntPtr]::Zero)   # ESC 关捕获框
                for ($i = 0; $i -lt 30 -and [W]::Find([uint32]$ph.Id, 'ClaunchCapWnd') -ne [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 100 }
                # ④ 模态关了之后热键必须恢复（闹鬼的“退出忘了复位 g_dlgOpen”）
                [void][W]::PostMessageW($wh, 0x0312, [IntPtr]1, [IntPtr]::Zero)
                $t3 = [Diagnostics.Stopwatch]::StartNew()
                while ($t3.ElapsedMilliseconds -lt 2500 -and -not [W]::IsWindowVisible($wh)) { Start-Sleep -Milliseconds 10 }
                if (-not [W]::IsWindowVisible($wh)) { $fail += '模态关掉后全局热键失灵（退出没复位 g_dlgOpen）' }

                # 再开一次，保持捕获框在前台时走主窗口的退出命令。
                $ch = Open-HotkeyCapture $dh $ph.Id
                if ($ch -eq [IntPtr]::Zero) { $fail += '热键：退出前未能重新打开捕获框' }
            }
            [void][W]::PostMessageW($wh, 0x0111, [IntPtr]1010, [IntPtr]::Zero)
            if (-not $ph.WaitForExit(6000)) { $fail += '热键：捕获框打开时退出卡住' }
        }
    } finally {
        if (-not $ph.HasExited) { $ph.Kill(); [void]$ph.WaitForExit(3000) }
    }

    # ---- 场景 15：设置页上的开关真的能改状态，改过的东西活过重启 -----------------
    # 场景 12/13 只证明设置页能开、不重开、能关，从没按下过任何一个控件。八行控件
    # 都是真子窗口（BS_OWNERDRAW 按钮），BM_CLICK 就走真实 WM_COMMAND，不必算坐标。
    # 证物选主题胶囊：SetThemePreset → CommitSettings → SaveConfig 当场落盘，所以
    # 同一进程里能核磁盘，重启后还能核“读回来的没被默认值抹掉”。两个方向各一次
    # ——只点一个方向的话，「按钮永远写 light」也能骗过它。
    Remove-Item $ini -Force -ErrorAction SilentlyContinue
    [IO.File]::WriteAllText($ini, $solo + "`r`n", [Text.UTF8Encoding]::new($true))
    foreach ($pass in @(@{ btn = 3002; want = 'light' }, @{ btn = 3001; want = 'dark' })) {
        $ctlId = [int]$pass.btn; $want = [string]$pass.want
        for ($cycle = 0; $cycle -lt 2; $cycle++) {
            $pc = Start-Process $dst -PassThru
            try {
                $wc = [IntPtr]::Zero
                for ($i = 0; $i -lt 40 -and $wc -eq [IntPtr]::Zero -and -not $pc.HasExited; $i++) {
                    Start-Sleep -Milliseconds 250
                    $wc = [W]::Find([uint32]$pc.Id, 'ClaunchLauncherWnd')
                }
                if ($wc -eq [IntPtr]::Zero) { $fail += "设置页控件($want)：主窗没出现"; break }
                if ($cycle -eq 1) {
                    # 第二轮不点任何东西：只重启再退，看配置里的值是不是照旧
                    Start-Sleep -Milliseconds 200
                } else {
                    [void][W]::PostMessageW($wc, 0x0111, [IntPtr]1104, [IntPtr]::Zero)   # IDM_SETTINGS
                    $dc = [IntPtr]::Zero
                    for ($i = 0; $i -lt 40 -and $dc -eq [IntPtr]::Zero; $i++) {
                        Start-Sleep -Milliseconds 100
                        $dc = [W]::Find([uint32]$pc.Id, 'ClaunchDialogWnd')
                    }
                    if ($dc -eq [IntPtr]::Zero) { $fail += "设置页控件($want)：设置页没开起来"; break }
                    $ctl = [W]::GetDlgItem($dc, $ctlId)
                    if ($ctl -eq [IntPtr]::Zero) {
                        $fail += "设置页控件($want)：找不到控件 $ctlId（胶囊编号改了，或那一行没建出来）"
                        break
                    }
                    [void][W]::PostMessageW($ctl, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)  # BM_CLICK
                    $hit = $false
                    for ($i = 0; $i -lt 30 -and -not $hit; $i++) {
                        Start-Sleep -Milliseconds 100
                        $hit = (Read-IniValue Theme Preset) -ceq $want
                    }
                    if (-not $hit) {
                        $fail += "设置页控件($want)：点了胶囊，配置里没出现 Preset=$want（按钮没接上命令，或没落盘）"
                    }
                    [void][W]::PostMessageW($dc, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)  # WM_CLOSE
                    Start-Sleep -Milliseconds 300
                }
                [void][W]::PostMessageW($wc, 0x0111, [IntPtr]1010, [IntPtr]::Zero)      # IDM_EXIT
                if (-not $pc.WaitForExit(6000)) { $fail += "设置页控件($want)：退出卡住"; break }
                if ((Read-IniValue Theme Preset) -cne $want) {
                    $fail += "设置页控件($want)：退出重写配置时把主题改回了别的值（读回来没生效）"
                }
            } finally {
                if (-not $pc.HasExited) { $pc.Kill(); [void]$pc.WaitForExit(3000) }
            }
        }
    }
    # ---- 场景 16：数值行的边界与步长，外观设置的整体提交与重启 ----
    # 控件 id 不是猜的：先把设置页的子窗口连 id 列出来核对（3020..3024 = 不贴边/上/左/右/下，
    # 3040/3042 = 不透明度 ∓，3043/3045 = 格子 ∓）。第一版按猜的 id 点，点到的是「贴下沿」。
    Remove-Item $ini -Force -ErrorAction SilentlyContinue
    [IO.File]::WriteAllText($ini, $solo + "`r`n", [Text.UTF8Encoding]::new($true))
    $pf = Start-Process $dst -PassThru
    try {
        $wf = [IntPtr]::Zero
        for ($i = 0; $i -lt 40 -and $wf -eq [IntPtr]::Zero -and -not $pf.HasExited; $i++) {
            Start-Sleep -Milliseconds 250
            $wf = [W]::Find([uint32]$pf.Id, 'ClaunchLauncherWnd')
        }
        if ($wf -eq [IntPtr]::Zero) { $fail += '数值行：主窗没出现' }
        else {
            # 点下去是 PostMessage，处理要等消息泵。固定 sleep 在门禁里就是「有时绿」——
            # 本轮第一版用 140ms，在负载下一半的点击都还没被派发。所以一律轮询到「值到了」。
            $themeOk = $false          # ⑥ 真跑到并验证完了才为真；没跑到就得报红，不能静静跳过
            $Click = {
                param($dlg, $id)
                $c = [W]::GetDlgItem($dlg, $id)
                if ($c -eq [IntPtr]::Zero) { return $false }
                [void][W]::PostMessageW($c, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)   # BM_CLICK
                return $true
            }
            [void][W]::PostMessageW($wf, 0x0111, [IntPtr]1104, [IntPtr]::Zero)   # IDM_SETTINGS
            $df = [IntPtr]::Zero
            for ($i = 0; $i -lt 40 -and $df -eq [IntPtr]::Zero; $i++) {
                Start-Sleep -Milliseconds 100
                $df = [W]::Find([uint32]$pf.Id, 'ClaunchDialogWnd')
            }
            if ($df -eq [IntPtr]::Zero) { $fail += '数值行：设置页没开起来' }
            else {
                if (!(& $Click $df 3050)) { $fail += '数值行缺少高级设置入口' }
                for ($i = 0; $i -lt 30 -and ![W]::IsWindowVisible([W]::GetDlgItem($df, 3040)); $i++) { Start-Sleep -Milliseconds 60 }
                if (![W]::IsWindowVisible([W]::GetDlgItem($df, 3040))) { $fail += '展开后未显示不透明度' }
                # ① 先减后加：默认就是上限 100，加号在边界上正确地不写盘，于是“点了没反应”
                #    与“没接上命令”分不开。先减一次才有可观察的落点。
                $a0 = Read-IniNumber Theme Alpha
                if (-not (& $Click $df 3040)) { $fail += '数值行：设置页上没有不透明度减号（3040）' }   # IDS_OPACITY_DEC
                else {
                    $a1 = Read-IniNumber Theme Alpha
                    for ($i = 0; $i -lt 24 -and (($null -eq $a1) -or ($null -ne $a0 -and $a1 -eq $a0)); $i++) {
                        Start-Sleep -Milliseconds 50
                        $a1 = Read-IniNumber Theme Alpha
                    }
                    if ($null -eq $a1) { $fail += '不透明度：点了减号，配置里还是没有 Alpha（没落盘）' }
                    elseif ($a1 -lt 30 -or $a1 -ge 100) { $fail += "不透明度：减一次后是 $a1，不在 [30,100)" }
                    elseif (-not (& $Click $df 3042)) { $fail += '数值行：设置页上没有不透明度加号（3042）' }
                    else {
                        $want = [Math]::Min(100, $a1 + 5)
                        # 必须等它**变成**新值：`$Get` 只在首次非空时返回，写盘还没落地时
                        # 读到的就是旧值 95——本轮第一版就是这么假的：滚动现学。
                        [void](Wait-IniNumber Theme Alpha $want)
                        $a2 = Read-IniNumber Theme Alpha
                        if ($a2 -ne $want) { $fail += "不透明度 ±：$a1 → $a2，加一次该是 $want" }
                    }
                }
                # ② 顶到 100 后：加号必须是**变灰**的。
                #    这里最初写的是“到顶了再点加号不该写盘”（mtime 证物），变异测试证明
                #    它永远绿：`if (v == g_opacity) break;` 那条防御根本不可达——RefreshSettings
                #    在边界上直接把按钮禁了，BM_CLICK 打不动禁用窗口。真正执行的规矩是
                #    `EnableWindow(INC, g_opacity < OPACITY_MAX)`，断言必须架在它上面。
                for ($i = 0; $i -lt 20 -and (Read-IniNumber Theme Alpha) -ne 100; $i++) { [void](& $Click $df 3042) }
                if ((Read-IniNumber Theme Alpha) -ne 100) {
                    $fail += "不透明度：点 20 次加号到不了 100（现 $(Read-IniNumber Theme Alpha)）"
                } else {
                    $inc = [W]::GetDlgItem($df, 3042); $dec = [W]::GetDlgItem($df, 3040)
                    if ([W]::IsWindowEnabled($inc)) {
                        $fail += '不透明度：已经到 100 上限，加号还是可点的（该变灰）'
                    }
                    if (-not [W]::IsWindowEnabled($dec)) {
                        $fail += '不透明度：在 100 上限时减号也不可点（上限只该灰加号）'
                    }
                    # 减一下回到 95：两个按钮都该恢复可点
                    [void](& $Click $df 3040)
                    [void](Wait-IniNumber Theme Alpha 95)
                    if (-not [W]::IsWindowEnabled($inc) -or -not [W]::IsWindowEnabled($dec)) {
                        $fail += '不透明度：从 100 减到 95 后±按钮没恢复可点（灰了不再亮）'
                    }
                }
                # ③ 开关行：翻一次真的变（两个方向都点，只点一边的话「永远写 1」也能骗过）
                $g0 = Read-IniNumber Theme GridLines
                if (-not (& $Click $df 3012)) { $fail += '设置页缺少简洁模式开关（3012）' }   # IDS_GRIDLINES
                elseif ($null -eq $g0) {
                    if (-not (Wait-IniNumber Theme GridLines 0)) { $fail += '开启简洁模式后应写入 GridLines=0' }
                    [void](& $Click $df 3012)
                    if (-not (Wait-IniNumber Theme GridLines 1)) { $fail += '关闭简洁模式后应写入 GridLines=1' }
                } else {
                    [void](Wait-IniNumber Theme GridLines (1 - $g0))
                    if ((Read-IniNumber Theme GridLines) -ne (1 - $g0)) { $fail += "简洁模式切换后 GridLines 仍为 $g0" }
                    [void](& $Click $df 3012)
                    if (-not (Wait-IniNumber Theme GridLines $g0)) { $fail += '简洁模式第二次切换没有恢复原值' }
                }
                # ④ 格子 ± 的步长必须互逆。
                #    坑在「回执值刚好等于种子」：$solo 里写的就是 Cell=48，而 48 正好是
                #    “减一步再加一步”的终点。若只等 48，读到的可能是**种子本身**（减号那次
                #    还没落盘），于是下一步的期望值就错了一格。所以每步都等一个**当下不可能
                #    存在**的值：先等 44（证明减号落地），再等 48（证明加号落地）。
                $c0 = Read-IniNumber Main Cell
                if ($null -eq $c0) { $fail += '格子大小：种子配置里没有 Cell，无从测步长' }
                elseif (-not (& $Click $df 3043)) { $fail += '数值行：设置页上没有格子减号（3043）' }   # IDS_CELL_DEC
                elseif (-not (Wait-IniNumber Main Cell ($c0 - 4))) {
                    $fail += "格子减号：$c0 减一次后是 $(Read-IniNumber Main Cell)，该是 $($c0 - 4)"
                }
                elseif (-not (& $Click $df 3045)) { $fail += '数值行：设置页上没有格子加号（3045）' }
                elseif (-not (Wait-IniNumber Main Cell $c0)) {
                    $fail += "格子 ±：减到 $($c0 - 4) 再加一次得 $(Read-IniNumber Main Cell)，该回到 $c0（步长不对称）"
                }
                # ⑤ 贴边胶囊：3 = 贴右沿（不是 4——4 是贴下沿，第一版就点错了那颗）
                if (-not (& $Click $df 3023)) { $fail += '数值行：设置页上没有贴右沿（3023）' }          # IDS_DOCK_RIGHT
                elseif (-not (Wait-IniNumber Main Dock 3)) { $fail += "贴边：点贴右沿后 Dock=$(Read-IniNumber Main Dock)，该是 3" }
                elseif (-not (& $Click $df 3020)) { $fail += '数值行：设置页上没有不贴边（3020）' }      # IDS_DOCK_OFF
                elseif (-not (Wait-IniNumber Main Dock 0)) { $fail += "贴边：点回不贴边后 Dock=$(Read-IniNumber Main Dock)，该是 0" }

                # ⑥ 颜色与透明度...：外观对话框是**唯一**没被碰过的窗口，它也是整单接受/整单拒绝
                #    的唯一实现处。
                #    必须按小节读：`[Main] Cell=48`（边长）与 `[Theme] Cell=FF0000`（格子色）同名！
                $p0 = Read-IniValue 'Theme' 'Preset'
                $cc0 = Read-IniValue 'Theme' 'Cell'
                $sz0 = Read-IniValue 'Main' 'Cell'
                $Appear = {
                    if (-not (& $Click $df 3003)) { return [IntPtr]::Zero }      # IDS_THEME_CUSTOM
                    $ap = [IntPtr]::Zero
                    for ($i = 0; $i -lt 40 -and $ap -eq [IntPtr]::Zero; $i++) {
                        Start-Sleep -Milliseconds 100
                        $ap = [W]::FindWith([uint32]$pf.Id, 'ClaunchDialogWnd', 1000)
                    }
                    return $ap
                }
                $ap = & $Appear
                if ($ap -eq [IntPtr]::Zero) { $fail += '外观设置：点“颜色与透明度...”没开出对话框（页里只有 STATIC/BUTTON，EDIT 1000 是它的身份证）' }
                else {
                    # 非法色 → 整单拒绝：对话框关掉、配置一点不动（不是“先写一半再报错”）
                    [W]::SetText([W]::GetDlgItem($ap, 1002), 'ZZZ')           # 格子色
                    [void][W]::PostMessageW([W]::GetDlgItem($ap, 1), 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)   # IDOK
                    for ($i = 0; $i -lt 30 -and [W]::IsWindow($ap); $i++) { Start-Sleep -Milliseconds 100 }
                    if ([W]::IsWindow($ap)) { $fail += '外观设置：填了非法颜色点确定，对话框没关（RunModal 没退出）' }
                    elseif ((Read-IniValue 'Theme' 'Preset') -ne $p0) {
                        $fail += "外观设置：非法颜色被接受了一半——Preset 从 $p0 变成 $(Read-IniValue 'Theme' 'Preset')"
                    }
                    elseif ((Read-IniValue 'Theme' 'Cell') -ne $cc0) {
                        $fail += "外观设置：非法颜色被写进去了——格子色从 $cc0 变成 $(Read-IniValue 'Theme' 'Cell')"
                    }
                    # 合法输入 → 主题变自定义、格子色落盘、不透明度跟着走，而**边长不能被动**
                    $ap = & $Appear
                    if ($ap -eq [IntPtr]::Zero) { $fail += '外观设置：第二次没开出对话框（上一个拒绝后状态没回滚）' }
                    else {
                        [W]::SetText([W]::GetDlgItem($ap, 1002), 'FF0000')
                        [W]::SetText([W]::GetDlgItem($ap, 1007), '90')          # 不透明度
                        [void][W]::PostMessageW([W]::GetDlgItem($ap, 1), 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)
                        for ($i = 0; $i -lt 40 -and [W]::IsWindow($ap); $i++) { Start-Sleep -Milliseconds 100 }
                        for ($i = 0; $i -lt 30 -and (Read-IniValue 'Theme' 'Preset') -ne 'custom'; $i++) { Start-Sleep -Milliseconds 100 }
                        if ((Read-IniValue 'Theme' 'Preset') -ne 'custom') {
                            $fail += "外观设置：改了格子色，Preset 还是 $(Read-IniValue 'Theme' 'Preset')（该是 custom）"
                        }
                        elseif ((Read-IniValue 'Theme' 'Cell') -ne 'FF0000') {
                            $fail += "外观设置：格子色写成了 $(Read-IniValue 'Theme' 'Cell')，该是 FF0000"
                        }
                        elseif ((Read-IniValue 'Theme' 'Alpha') -ne '90') {
                            $fail += "外观设置：不透明度写成了 $(Read-IniValue 'Theme' 'Alpha')，该是 90"
                        }
                        elseif ((Read-IniValue 'Main' 'Cell') -ne $sz0) {
                            $fail += "外观设置：边长被主题色顶掉了——[Main] Cell 从 $sz0 变成 $(Read-IniValue 'Main' 'Cell')（同名键撞车）"
                        }
                        # 不透明度越界 → 整单拒绝（ClampOpacity 唯一调用点就在这）
                        $ap = & $Appear
                        if ($ap -eq [IntPtr]::Zero) { $fail += '外观设置：第三次没开出对话框（两次成功应用后就打不开了）' }
                        else {
                            [W]::SetText([W]::GetDlgItem($ap, 1007), '200')
                            [void][W]::PostMessageW([W]::GetDlgItem($ap, 1), 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)
                            for ($i = 0; $i -lt 30 -and [W]::IsWindow($ap); $i++) { Start-Sleep -Milliseconds 100 }
                            Start-Sleep -Milliseconds 300
                            if ((Read-IniValue 'Theme' 'Alpha') -ne '90') {
                                $fail += "外观设置：不透明度填 200 被接受了——盘上 Alpha=$(Read-IniValue 'Theme' 'Alpha')（该仍为 90）"
                            }
                            elseif ((Read-IniValue 'Theme' 'Cell') -ne 'FF0000') {
                                $fail += "外观设置：同一趟被拒的单里其余项却变了——格子色从 FF0000 变成 $(Read-IniValue 'Theme' 'Cell')"
                            }
                            $themeOk = $true
                        }
                    }
                }
                [void][W]::PostMessageW($df, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)   # WM_CLOSE
                Start-Sleep -Milliseconds 300
            }
            [void][W]::PostMessageW($wf, 0x0111, [IntPtr]1010, [IntPtr]::Zero)        # IDM_EXIT
            if (-not $pf.WaitForExit(6000)) { $fail += '数值行：退出卡住' }
            # 自定义主题要活过下一次启动：启动读盘 + 干净退出（会再存一次）后两个 Cell 都还在
            if (-not $themeOk) {
                $fail += '外观设置：自定义主题那段没跑到（⑥ 的前置没满足），重启存活与同名键撞车都未验证'
            } else {
                $p1 = Read-IniValue 'Theme' 'Preset'
                $c1x = Read-IniValue 'Theme' 'Cell'
                $s1 = Read-IniValue 'Main' 'Cell'
                if ($p1 -ne 'custom') { $fail += "自定义主题：⑥ 说设成了 custom，盘上却是 $p1" }
                elseif ($c1x -ne 'FF0000') { $fail += "自定义主题：⑥ 说格子色是 FF0000，盘上却是 $c1x" }
                else {
                    # 插入可观测的标记，只有产品重写这份 ini 才会消失。
                    $marker = '# e2e restart marker'
                    [IO.File]::AppendAllText($ini, "$marker`r`n")
                    $null = Invoke-Exit $dst '自定义主题'
                    if ([IO.File]::ReadAllText($ini).Contains($marker)) {
                        $fail += '自定义主题：重启后没有重写临时配置'
                    }
                    $p2 = Read-IniValue 'Theme' 'Preset'
                    $c2x = Read-IniValue 'Theme' 'Cell'
                    $s2 = Read-IniValue 'Main' 'Cell'
                    if ($p2 -ne 'custom') { $fail += "自定义主题：重启一次就丢了——Preset 从 custom 变回 $p2" }
                    elseif ($c2x -ne 'FF0000') { $fail += "自定义主题：重启后格子色从 FF0000 变成 $c2x" }
                    elseif ($s2 -ne $s1) { $fail += "重启后 [Main] Cell 从 $s1 变成 $s2（两个 Cell 撞车）" }
                }
            }
        }
    } finally {
        if (-not $pf.HasExited) { $pf.Kill(); [void]$pf.WaitForExit(3000) }
    }

} finally {
    Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
}

if ($fail) { $fail | ForEach-Object { Write-Host "FAIL: $_" }; exit 1 }
if ($undet) {
    $undet | ForEach-Object { Write-Host "未测量：$_" -ForegroundColor Yellow }
    exit 2
}
Write-Host 'e2e green: 转义往返 / 干净退出 / 原子替换 / 坏配置留底 / 断号不漏读 / 键控从零起步且不重复启动 / 空字段不留空 / 唤出延迟在预算内 / 驻留不泄漏 / 只读配置不丢改动 / 第二个实例不起来 / 设置页能开关且不漏 / 热键捕获框能取消且泵不死 / 全局热键切换且被模态吞 / 设置数值与外观重启'
