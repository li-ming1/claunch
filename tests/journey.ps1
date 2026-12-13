# tests/journey.ps1 — 用户旅程：真 exe + 真文件拖入 + 重启，只看「落盘的东西对不对」
#
#   pwsh -File tests/journey.ps1
#
# 为什么另起一个门禁：其余九类探针都是**机制级**的——seqtest 直接调 ItemAdd/ItemSetGroup，
# cfgtest 直接喂一段 ini 文本，gridtest 直接改全局变量。它们证明了零件对，没证明过一次
# 「用户装好、拖进三个程序、关掉、再打开，那三个还在、顺序没乱」。
# 这个脚本只做一件事：把这条旅程走一遍，然后只信两样东西——claunch.ini 的字节，和
# claunch.bak 有没有出现（程序读不懂自己写的东西时唯一的自报信号）。
#
# 动作用的是真用户动作：WM_DROPFILES（资源管理器拖进来的就是它）+ IDM_EXIT（菜单退出，
# 只有这条路径会 SaveConfig）。不碰任何内部函数，也不读程序内存。
param([string]$Exe = (Join-Path $PSScriptRoot '..\claunch.exe'), [switch]$Keep)
$ErrorActionPreference = 'Stop'
if (-not (Test-Path $Exe)) { throw "找不到 $Exe：先跑 pwsh -File build.ps1" }

$fail = @()
$script:last = ''

# 同一个互斥体只允许一个实例：有残留会导致新开的那个把命令转交过去就退出，
# 整个旅程会「全绿但什么都没做」。检查方式和 e2e 一致。
$created = $false
$probe = [System.Threading.Mutex]::new($false, 'claunch_single_instance', [ref]$created)
$probe.Dispose()
if (-not $created) { throw '同会话已有 claunch 在跑（同名互斥体已被占用），先退出它再测' }

Add-Type -TypeDefinition @'
using System; using System.Text; using System.Runtime.InteropServices;
public static class J {
    public delegate bool Proc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] public static extern bool EnumWindows(Proc p, IntPtr l);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("kernel32.dll")] public static extern IntPtr GlobalAlloc(uint f, UIntPtr n);
    [DllImport("kernel32.dll")] public static extern IntPtr GlobalLock(IntPtr h);
    [DllImport("kernel32.dll")] public static extern bool GlobalUnlock(IntPtr h);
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
    // 造一个 DROPFILES 块：20 字节头 + 宽字符双零结尾路径表。fWide=1。
    public static IntPtr MakeDrop(string[] files) {
        var sb = new StringBuilder();
        foreach (var f in files) { sb.Append(f); sb.Append('\0'); }
        sb.Append('\0');
        int chars = sb.Length, total = 20 + chars * 2;
        IntPtr h = GlobalAlloc(0x0042, (UIntPtr)total);      // GMEM_MOVEABLE|GMEM_ZEROINIT
        IntPtr p = GlobalLock(h);
        Marshal.WriteInt32(p, 0, 20);                        // pFiles = 头部长度
        Marshal.WriteInt32(p, 16, 1);                        // fWide
        Marshal.Copy(sb.ToString().ToCharArray(), 0, (IntPtr)(p.ToInt64() + 20), chars);
        GlobalUnlock(h);
        return h;
    }
}
'@

$dir = Join-Path ([IO.Path]::GetTempPath()) ('claunch-journey-' + [Guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Path $dir -Force | Out-Null
$dst = Join-Path $dir 'claunch.exe'
$ini = Join-Path $dir 'claunch.ini'
$bak = Join-Path $dir 'claunch.bak'
Copy-Item $Exe $dst

# 走一遍「启动 → 动作 → 菜单退出」。动作按顺序发，中间留一点时间让消息泵处理。
# 注意：-drops 收的是「一组文件 = 一次拖放」，所以 [object[]] 而不是 [string[]]——
# [string[]] 会把 @(, $files) 这种嵌套摊平成一个空格拼起来的假路径，然后拖入静默失效。
function Invoke-Run([object[]]$drops = @(), [int[]]$cmds = @()) {
    $p = Start-Process $dst -PassThru
    $hwnd = [IntPtr]::Zero
    for ($i = 0; $i -lt 40 -and $hwnd -eq [IntPtr]::Zero -and -not $p.HasExited; $i++) {
        Start-Sleep -Milliseconds 250
        $hwnd = [J]::Find([uint32]$p.Id, 'ClaunchLauncherWnd')
    }
    if ($p.HasExited) { $fail += "启动后自己退了 rc=$($p.ExitCode)：看 claunch_crash.txt"; return }
    if ($hwnd -eq [IntPtr]::Zero) { $fail += '10 秒内没等到主窗口'; $p.Kill(); return }
    foreach ($d in $drops) { Start-Sleep -Milliseconds 400; $null = [J]::PostMessageW($hwnd, 0x0233, [J]::MakeDrop($d), [IntPtr]::Zero) }   # WM_DROPFILES
    foreach ($c in $cmds) { Start-Sleep -Milliseconds 400; $null = [J]::PostMessageW($hwnd, 0x0111, [IntPtr]$c, [IntPtr]::Zero) }          # WM_COMMAND
    Start-Sleep -Milliseconds 400
    $null = [J]::PostMessageW($hwnd, 0x0111, [IntPtr]1010, [IntPtr]::Zero)                                                                # IDM_EXIT
    if (-not $p.WaitForExit(15000)) { $fail += '发退出命令后 15 秒没退：SaveConfig 卡住了？'; $p.Kill() }
    if ($p.ExitCode -ne 0) { $fail += "退出码 $($p.ExitCode)（正常路径应当是 0）" }
    if (Test-Path $bak) { $fail += '出现了 claunch.bak：程序读不懂自己写出去的配置' }
    if (Test-Path (Join-Path $dir 'claunch.tmp')) { $fail += '留下了 claunch.tmp：原子写没换名成功' }
    if (Test-Path $ini) { $script:last = [Convert]::ToBase64String([IO.File]::ReadAllBytes($ini)) }
}

function Step([string]$name) { Write-Host "  $name" }
function Assert([bool]$ok, [string]$what) { if (-not $ok) { $script:fail += $what } else { Write-Host "    ok $what" } }
# ini 里 [Items] 之后的条目行，按磁盘顺序
function Items {
    $lines = @(Get-Content $ini -Encoding UTF8)
    $start = [Array]::IndexOf($lines, '[Items]')
    if ($start -lt 0) { return @() }
    return @($lines | Select-Object -Skip ($start + 1) | Where-Object { $_ -match '^I\d+=' })
}

try {
    Step 'J1 首次运行：配置文件自己建出来，条目空着'
    Invoke-Run
    Assert (Test-Path $ini) 'claunch.ini 已生成'
    $txt = Get-Content $ini -Raw -Encoding UTF8
    foreach ($sec in '[Main]', '[Theme]', '[Groups]', '[Items]') { Assert ($txt.Contains($sec)) "有 $sec 节" }
    Assert ((Items).Count -eq 0) '新装是空格子（不塞默认条目）'

    Step 'J2 原地重启：读→写必须是不动点'
    Invoke-Run
    Assert ($script:last -eq [Convert]::ToBase64String([IO.File]::ReadAllBytes($ini))) '重启后配置一个字节都没变'

    Step 'J3 拖进三个程序：条目出现、顺序等于拖入顺序、名字从文件名派生'
    # Win11 把画图搬去了商店应用，regedit 也可能不在。用任何必有的系统文件当素材——
    # 这台机器上验的是「拖进来的路径与顺序原样落盘」，不关心能不能启动。
    $files = @('cmd.exe', 'notepad.exe', 'kernel32.dll' | ForEach-Object { Join-Path $env:SystemRoot "System32\$_" } | Where-Object { Test-Path $_ } | Select-Object -First 3)
    if ($files.Count -lt 3) { throw "找不够三个系统文件当拖入素材（实得 $($files.Count)）" }
    Invoke-Run -drops @(, $files)
    $it = Items
    Assert ($it.Count -eq 3) "拖入 3 个 → 3 条（实得 $($it.Count)）"
    $want = @($files | ForEach-Object { [IO.Path]::GetFileNameWithoutExtension($_) })
    for ($i = 0; $i -lt 3 -and $i -lt $it.Count; $i++) {
        $f = $it[$i] -split '\|'
        $f[0] = $f[0] -replace '^I\d+=', ''          # 去掉行首的序号，剩下才是名字
        Assert ($f[0] -eq $want[$i]) "第 $($i + 1) 条顺序正确：$($f[0]) 应为 $($want[$i])"
        Assert ($f[1] -eq $files[$i]) "第 $($i + 1) 条路径原样落盘"
    }

    Step 'J4 关掉再打开：三个条目还在、顺序没乱、字节不动'
    Invoke-Run
    $it2 = Items
    Assert ($it2.Count -eq 3) '重启后仍是 3 条'
    Assert (($it2 -join '|') -eq ($it -join '|')) '重启后条目内容与顺序完全一致'

    Step 'J5 再拖一次同一个文件：允许重复（同路径不同参数是正当用法），新条目落在末尾'
    Invoke-Run -drops @(, @($files[0]))
    $it3 = Items
    Assert ($it3.Count -eq 4) "同一文件拖两次 → 4 条，不静默去重（实得 $($it3.Count)）"
    Assert (($it3[0..2] -join '|') -eq ($it -join '|')) '原有 3 条的顺序没被打乱'
}
finally {
    if (-not $Keep) { Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue }
    else { Write-Host "  保留现场：$dir" }
}

if ($fail.Count) {
    Write-Host ''
    foreach ($f in $fail) { Write-Host "FAIL: $f" -ForegroundColor Red }
    Write-Host '!!! journey FAILED' -ForegroundColor Red
    exit 1
}
Write-Host 'PASS journey: 首次建配置 / 重启不动点 / 拖入顺序 / 重启后仍在 / 重复拖入不去重' -ForegroundColor Green
