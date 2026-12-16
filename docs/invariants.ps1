# 架构不变量（Enforceable Architecture）
#
# 这里每一条都来自一次真实教训。CI 与本机跑同一份脚本：
#   pwsh -File build.ps1                           # 编译（CI 跑同一份）
#   pwsh -File docs\invariants.ps1                 # 需先 build.ps1（要 claunch.exe）
#   pwsh -File docs\invariants.ps1 -SkipBinary     # 只做源码级检查
#
# 判据的唯一事实源在 docs/ARCHITECTURE.md（分段表、扩展手册）。本文件只是把
# 它变成机器可执行的断言；两边冲突时先改文档再改这里。
#
# 新增规范的姿势：先写断言让它红，再改代码让它绿。断言必须能指出「哪个名字、
# 哪个文件」，否则下一个人只会看到一条无信息量的失败。
#
# 取函数体时一律以 `\r?\n\}` 收尾。R77 教训：唯一一条没有收尾符的写法
# （'(?s)static void OnSize...*?ClampScroll();...'）平时看着没问题，等到辖区外侧
# 出现同样的语句，`.*?` 就滑到那边去，断言在「绿」的状态下什么都不检查了。
# 列首的 `}` 只有函数结尾与文件作用域的 `};`（五处初始化表），都在 0 缩进，
# 所以「首个列首 }」就是函数边界——但只有带上那个收尾符才成立。

param(
    [string]$Exe = "claunch.exe",
    [switch]$SkipBinary
)

$ErrorActionPreference = "Stop"
$fail = @()
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location $root
$src = Get-Content claunch.c -Raw
# 「什么算一个函数」只有一个解析处（docs/invnums.ps1）。R112 把它提到最前面：
# 不变量 12（第 ~175 行）与 tools/covermap.ps1 都得用它，两处各写一条正则就重演 R102。
. (Join-Path $PSScriptRoot 'invnums.ps1')

# 56 摘取式自己得先命中。下面每一条检查都是「Match($src, '(?s)static …`{`(.*?)`}') 拿到函数体，
#    再对函数体做 `-notmatch`」。而**函数改了名，Match 就失败 → 组是空字符串 → 空字符串
#    不匹配任何东西 → 每一条 `-notmatch` 都通过**。于是不变量从「检查」变成「装饰」，
#    而且全绿。这比任何产品缺陷都贵：它是其他所有结论的地基。
#    所以这里拿本文件自己审一遍：所有 (?s) 摘取式必须能在当前源码里命中。
#    注释里的反例（形如 `OnSize...*?ClampScroll()`）用 `...` 标出来，跳过。
$selfAudited = 0
$selfPat = "'(\(\?s\)(?!###)[^']*)'"        # 必须带捕获组：少了它就是拿空串去 Match，永远命中
foreach ($lit in [regex]::Matches((Get-Content $MyInvocation.MyCommand.Path -Raw), $selfPat) |
                  ForEach-Object { $_.Groups[1].Value }) {
    # 捕获组为空 = 自审正则本身写错了（曾经就少写过括号，于是拿 "" 去 Match，永远绿）
    if (-not $lit -or $lit -notmatch '^\(\?s\)') {
        Write-Host "FAIL: 自审摘到的字面量不对（$($selfPat) 少了捕获组？）：「$lit」"
        $fail += '自审正则写错'
        continue
    }
    if ($lit -match '\.\.\.|…') { continue }   # 注释里举的反例（省略号是 ASCII 三点或中文…）
    $selfAudited++
    # 只查“命不命中”。曾想再加一条“花括号成对 = 拿到的是完整函数体”，实测造不出它的牙：
    # 在函数体开头插一个顶格 } 会把主体截成 0/0（平得对），而其他断言（必须含 X）已经会红。
    # 证明不了会炸的门禁不放进来。
    $hit = $false
    try { $hit = [regex]::Match($src, $lit).Success } catch { $hit = $false }
    if (-not $hit) {
        # 立刻说：后面若因空字符串继续跑，异常提前掀桌也不会把这句吞掉
        Write-Host "FAIL: 摘取式在 claunch.c 里没命中（那条不变量在空转，改了名就同步这里）: $lit"
        $fail += "摘取式没命中: $lit"
    }
}
if ($selfAudited -lt 30) {
    Write-Host "FAIL: 只自审出 $selfAudited 条摘取式（本文件被改坏，或自审正则本身失效）"
    $fail += '自审正则失效'
}

# 59 每个注册的窗口类，测试里至少被提到一次。
# 零引用不一定漏测（可能直接用类名），但零引用一定是这个窗口没人碰过：R97 就是靠人数
# 发现 ClaunchCapWnd 是 0，而热键捕获框卡死会让整个消息泵停摆。有引用 ⇏ 测过，
# 所以这条只能防“完全没人看过”，不代替行为断言。
$reg = [regex]::Matches($src, 'RegClass\(\s*([A-Z_][A-Z0-9_]*)\s*,')
if ($reg.Count -eq 0) { $fail += '找不到任何 RegClass 调用（抢取式失效？）' }
$testText = ''
foreach ($tf in 'e2e.ps1', 'journey.ps1', 'smoke.ps1', 'cellpix.ps1', 'pixels.ps1') {
    $p = Join-Path $root 'tests' $tf
    if (Test-Path $p) { $testText += [IO.File]::ReadAllText($p) }
}
foreach ($m in $reg) {
    $cls = $m.Groups[1].Value
    $lit = [regex]::Match($src, '#define\s+' + [regex]::Escape($cls) + '\s+L"([^"]+)"').Groups[1].Value
    if (-not $lit) { $fail += "窗口类 $cls 找不到字符串定义（抢取式失效？）"; continue }
    if ($testText -notmatch [regex]::Escape($lit)) {
        $fail += "窗口类 $lit（$cls）在 tests/ 里一次都没出现（没人碰过这个窗口）"
    }
}

# 60 像素栗的区域边界必须从产品几何派生，不能写百分比。
# R99 实录：侧栏/标题用的是 10% / 5.5%，而真值是 S_(84)=105 / S_(34)=42（差 20%），
# 标题区把侧栏顶上那格挖了进去，悬停名字的变化量被稀释到 0.38%。改产品几何时
# 这里必须跟着红，否则探针会默默量一块已经不存在的区域。
$kSide = [regex]::Match($src, 'g_sideW = (\d+)')
$kTitle = [regex]::Match($src, '#define TITLEBAR_H\s+S_\((\d+)\)')
$pxText = Get-Content -LiteralPath 'tests/pixels.ps1' -Raw
if (-not $kSide.Success) { $fail += '找不到 g_sideW 初值（抢取式失效？）' }
elseif ($pxText -notmatch [regex]::Escape("Round($($kSide.Groups[1].Value) * `$kdpi / 96)")) {
    $fail += "pixels.ps1 的侧栏宽度不是从 g_sideW=$($kSide.Groups[1].Value) 派生的"
}
if (-not $kTitle.Success) { $fail += '找不到 TITLEBAR_H 的 S_() 初值（抢取式失效？）' }
elseif ($pxText -notmatch [regex]::Escape("Round($($kTitle.Groups[1].Value) * `$kdpi / 96)")) {
    $fail += "pixels.ps1 的标题高不是从 TITLEBAR_H=S_($($kTitle.Groups[1].Value)) 派生的"
}

if (-not $SkipBinary) {
    if (-not (Test-Path $Exe)) { throw "找不到 $Exe：先跑 pwsh -File build.ps1" }

    # 1 导入表恰好是这 7 个系统 DLL：多一个就是拖进了新的运行时
    $want = @('kernel32.dll', 'user32.dll', 'shell32.dll', 'gdi32.dll', 'imm32.dll',
              'advapi32.dll', 'ole32.dll')
    & (Join-Path $root 'tools/msvc.ps1') -Tool dumpbin.exe
    $imports = & dumpbin.exe /nologo /dependents $Exe 2>&1 | Out-String
    if ($LASTEXITCODE -ne 0) { $fail += "import table: dumpbin 失败 ($LASTEXITCODE)" }
    $got = @([regex]::Matches($imports, '(?im)^\s+(\S+\.dll)\s*$') |
             ForEach-Object { $_.Groups[1].Value.ToLowerInvariant() } | Sort-Object -Unique)
    $diff = Compare-Object $want $got
    if ($diff) { $fail += "import table drift: $($diff | Out-String)" }

    # 5 体积预算：整程序小是卖点，慢一点漫涨看不出来，硬卡住
    $sz = (Get-Item $Exe).Length
    Write-Host "claunch.exe = $sz bytes"
    if ($sz -gt 100000) { $fail += "size budget exceeded: $sz > 100000" }
}

# 2 按小节和键名对账。Main.Cell 与 Theme.Cell 同名，wcmp_ 区分大小写。
# 调色板只在实际使用键表的读写点展开，移除循环也要能发现缺失。
$paletteRows = [regex]::Matches($src, '\{ L"(\w+)",\s*offsetof\(Palette, (\w+)\),')
$readKeys = @()
$writeKeys = @()
$section = ''
$tokens = 'wcmp_\((section|key), L"(\w+)"\)|PaletteField\(key\)|FmtLine\(out, L"(?:\[(\w+)\]|(\w+|%s)=)'
foreach ($token in [regex]::Matches($src, $tokens)) {
    $parts = $token.Groups
    if ($parts[1].Value -eq 'section') { $section = $parts[2].Value }
    elseif ($parts[1].Value -eq 'key') { $readKeys += "$section.$($parts[2].Value)" }
    elseif ($parts[3].Success) { $section = $parts[3].Value }
    elseif ($parts[4].Value -eq '%s') {
        foreach ($row in $paletteRows) { $writeKeys += "$section.$($row.Groups[1].Value)" }
    } elseif ($parts[4].Success) { $writeKeys += "$section.$($parts[4].Value)" }
    else {
        foreach ($row in $paletteRows) { $readKeys += "$section.$($row.Groups[1].Value)" }
    }
}
$drift = Compare-Object $readKeys $writeKeys -CaseSensitive
if ($drift -or !$readKeys.Count) { $fail += "ini key drift (read vs written): $($drift | Out-String)" }
foreach ($dup in ($readKeys | Group-Object -CaseSensitive | Where-Object Count -gt 1)) {
    $fail += "ini key drift: 重复设置 $($dup.Name)"
}

# 3 禁 CRT 拼装原语：项目自带 wcpy/wcat/wfmt 与有界版本，混用会拖回 CRT 或漏 NUL
foreach ($bad in '\bmalloc\s*\(', '\bsprintf\s*\(', '\bswprintf\s*\(', '\bstrcpy\s*\(',
                 '\bwcscpy\s*\(', '\bstrcat\s*\(', '\bwcscat\s*\(') {
    if ($src -match $bad) { $fail += "forbidden primitive: $bad" }
}

# 3b 唯一实现：自身 exe 路径只经 SelfPath()。曾经四个调用点各写一遍
#    GetModuleFileNameW，只有两个记得超长时 API 不写结尾 0 —— 新增一处漏封口，
#    就是未终止的路径拼进命令行 / 注册表
$selfCalls = [regex]::Matches($src, '\bGetModuleFileNameW\s*\(').Count
if ($selfCalls -ne 1) {
    $fail += "GetModuleFileNameW 应只出现在 SelfPath 里（实 $selfCalls 处）"
}

# 12 容量参数必须用 ACNT(...) 取自目标数组自己的声明，不手写数字也不写 MAX_PATH：
#    wcpy(dst, 48, ...) 里的 48 是结构体声明的第二份副本，改尺寸就错位
#    （读短=静默截断，读长=越界写）。DlgField 初始化的容量列同理。
#    参数里现算的派生表达式（如 ACNT(tmp) - (len - iniLen)）不受此限
$capSites = @()
# 容量形参（int cch/cap）由签名自己发现——新加一个带缓冲的函数，检查自动跟上来
$capFns = @{}
foreach ($f in Get-SourceFunctions -Src $src) {
    $parts = $f.Params -split ','
    for ($i = 0; $i -lt $parts.Count; $i++) {
        if ($parts[$i] -match '\bint\s+(cch|cap)\b') { $capFns[$f.Name] = $i }
    }
}
foreach ($fn in $capFns.Keys) {
    $idx = $capFns[$fn]
    foreach ($m in [regex]::Matches($src, '\b' + [regex]::Escape($fn) + '\s*\(')) {
        # 按顶层逗号切实参：字符串里的逗号、嵌套调用的逗号不算分隔符
        $i = $m.Index + $m.Length
        $depth = 1; $args = @(); $cur = New-Object System.Text.StringBuilder; $inStr = $false
        while ($i -lt $src.Length -and $depth -gt 0) {
            $c = $src[$i]
            if ($inStr) { if ($c -eq '"') { $inStr = $false }; [void]$cur.Append($c) }
            elseif ($c -eq '"') { $inStr = $true; [void]$cur.Append($c) }
            elseif ($c -eq '(') { $depth++; [void]$cur.Append($c) }
            elseif ($c -eq ')') { $depth--; if ($depth -gt 0) { [void]$cur.Append($c) } }
            elseif ($c -eq ',' -and $depth -eq 1) { $args += $cur.ToString().Trim(); [void]$cur.Clear() }
            else { [void]$cur.Append($c) }
            $i++
        }
        if ($depth -ne 0) { continue }
        $args += $cur.ToString().Trim()          # 最后一个实参没有尾逗号，循环退出后才收
        if ($idx -ge $args.Count) { continue }
        if ($args[$idx] -match '^(?:\d+|MAX_PATH)$') {
            $fail += "$fn 的容量实参是字面量 $($args[$idx])（形参 cch）"
        }
    }
}
# 系统 API 的容量位（签名不在本文件里，只能点名）：ExpandEnvironmentStringsW(src, buf, cch)
$capSites += [regex]::Matches($src, '(?m)\bExpandEnvironmentStringsW\([^,\r\n]+,\s*[^,\r\n]+,\s*(?:\d+|MAX_PATH)\s*[,)]')
$capSites += [regex]::Matches($src, '(?m)\{\s*L"[^"]*",\s*[^,\r\n]+,\s*(?:\d+|MAX_PATH)\s*,')
# 同一份容量的第三个副本：截断判定 `if (wfmt(buf, ACNT(buf), ...) < 300)`
$capSites += [regex]::Matches($src, '(?m)\b(wfmt|wcpy|wcat)\([^;\r\n]*\)\s*[<>]=?\s*(?:\d+|MAX_PATH)\b')
# 字节搬运 API 的尺寸位：memcpy(dst, src, 48) 里的 48 是不经过 cch 形参的容量副本，
# 也是「把 SZ_ITEM_PATH 换回 48」最自然的入口。目前全仓 0 处违规（都是 SZ_* / sizeof）
$capSites += [regex]::Matches($src, '(?m)\b(memcpy|memmove|CopyMemory|RtlCopyMemory)\s*\([^;\r\n]*?,\s*(?:\d+|MAX_PATH)\s*[,)]')
foreach ($m in $capSites) { $fail += "裸字面量当容量: $($m.Value.Trim())" }

# 4 单一大编译单元：拆文件会掉 /GL /LTCG 的跨函数优化，也动摇「单文件」卖点
$tu = @(Get-ChildItem *.c, *.asm | ForEach-Object Name | Sort-Object)
if (($tu -join ',') -ne 'claunch.asm,claunch.c') {
    $fail += "translation units changed: $($tu -join ',')"
}

# 6 分段表：代码里的段标记必须与 docs/ARCHITECTURE.md 第 2 节逐条对应。
#   段名是并行开发的地图：多一个未登记的段，下一个人就多一处「该放哪」的猜测
$arch = Get-Content docs/ARCHITECTURE.md -Raw
$wantSec = [regex]::Matches($arch, '(?m)^\| \d+ \| ([^|]+?) \| L\d') |
           ForEach-Object { $_.Groups[1].Value.Trim() }
$gotSec  = [regex]::Matches($src, '(?m)^// -{4,} (.+?)\s*$') |
           ForEach-Object { $_.Groups[1].Value }
if ($wantSec.Count -ne $gotSec.Count) {
    $fail += "分段数量: 代码 $($gotSec.Count) 段 / 文档 $($wantSec.Count) 段"
}
for ($i = 0; $i -lt [Math]::Min($wantSec.Count, $gotSec.Count); $i++) {
    if ($wantSec[$i] -ne $gotSec[$i]) {
        $fail += "第 $($i+1) 段对不上：代码 '$($gotSec[$i])' / 文档 '$($wantSec[$i])'"
        break
    }
}
# 6b 空段：段头下得真住东西。一段只剩一行注释就跟着下一个段头，说明它在某次
#    拆分里被“搬空”了——剩下的名字会把人（和 agent）引到错的地方找函数。
#    三者取一：段头连同空壳删掉，或者把内容搬回来
$secHdr = [regex]::Matches($src, '(?m)^// -{4,} (.+?)\s*$')
for ($i = 0; $i -lt $secHdr.Count; $i++) {
    $from = $secHdr[$i].Index + $secHdr[$i].Length
    $to   = if ($i + 1 -lt $secHdr.Count) { $secHdr[$i + 1].Index } else { $src.Length }
    $body = $src.Substring($from, $to - $from)
    $codeLines = ($body -split "\r?\n" | Where-Object { $_.Trim() -ne '' -and $_.Trim() -notmatch '^//' }).Count
    if ($codeLines -lt 3) {
        $fail += "空段（内容 $codeLines 行）: $($secHdr[$i].Groups[1].Value)"
    }
}

# 7 调色板 SSOT：Palette 的每个字段必须在 kPalKeys 里恰好出现一次（反之亦然）。
#   漏一行 = 这个颜色不落盘，重启就回到预设值——肉眼看代码看不出来
$palBody = [regex]::Match($src, '(?s)typedef struct \{\s*(.*?)\} Palette;').Groups[1].Value
$fields  = [regex]::Matches($palBody, 'COLORREF (\w+);') | ForEach-Object { $_.Groups[1].Value }
$rows = $paletteRows | ForEach-Object { $_.Groups[2].Value }
foreach ($dup in ($rows | Group-Object | Where-Object Count -gt 1)) {
    $fail += "kPalKeys 重复行: $($dup.Name)"
}
$palDrift = Compare-Object ($fields | Sort-Object) ($rows | Sort-Object)
if ($palDrift) { $fail += "Palette 字段与 kPalKeys 不一致: $($palDrift | Out-String)" }

# 8 全局状态登记：每个文件级 g_* 都必须在 ARCHITECTURE.md 3.1 节登记（含声明段）。
#   状态没登记 = 没人知道谁写它、改它该去哪改；反向也查，防止表里留下已删的名字
$decl = @([regex]::Matches($src, '(?m)^static\s[^;{}]*;\s*(?://.*)?$') |
        Where-Object { $_.Value -notmatch '\)\s*;' } |
        ForEach-Object { [regex]::Matches($_.Value, '\b(g_[A-Za-z0-9_]+)') } |
        ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique)
$regBlock = [regex]::Match($arch, '(?s)### 3\.1 .*?(?=\r?\n## )').Value
$reg = @([regex]::Matches($regBlock, '`([^`]+)`') |
       ForEach-Object { $_.Groups[1].Value -split '\s+' } |
       Where-Object { $_ -match '^g_[A-Za-z0-9_]+$' } | Sort-Object -Unique)
if (-not $decl.Count -or -not $reg.Count) { $fail += '不变量 8/9 解析失败：代码或 3.1 节没抽到名字（格式变了？）' }
$stDrift = Compare-Object -ReferenceObject $decl -DifferenceObject $reg
if ($stDrift) {
    $miss  = @($stDrift | Where-Object SideIndicator -eq '<=' | ForEach-Object InputObject)
    $stale = @($stDrift | Where-Object SideIndicator -eq '=>' | ForEach-Object InputObject)
    if ($miss.Count)  { $fail += "全局状态未登记（代码有、3.1 节无）: $($miss -join ' ')" }
    if ($stale.Count) { $fail += "3.1 节登记了代码里不存在的状态: $($stale -join ' ')" }
}

# 9 §2 契约名存在性：分段表「对外契约」列里写的每个标识符必须在代码里真存在。
#   契约名是并行开发的路由表，改名不改表 = 下一个人按图索骥扑空
$missing = @()
foreach ($l in ($arch -split "`r?`n")) {
    if ($l -notmatch '^\|\s*\d+\s*\|') { continue }
    $cells = $l -split '\|'
    if ($cells.Count -lt 6) { continue }
    foreach ($m in [regex]::Matches($cells[5], '`([^`]+)`')) {
        foreach ($t in ($m.Groups[1].Value -split '\s+')) {
            if ($t -notmatch '^[A-Za-z_][A-Za-z0-9_]*$') { continue }
            if ($src -notmatch "\b$([regex]::Escape($t))\b") {
                $missing += "$t （段$($cells[2].Trim())）"
            }
        }
    }
}
if ($missing.Count) { $fail += "契约名在代码里找不到: $($missing -join ' ')" }

# 10 设置页四条路径同步：自绘控件是在 CreateSettingsPage 里逐个建的，行为在
#    HandleSettingsCommand 的 switch 里分派。漏一个 case = 点了没反应的死按钮，
#    而编译器不报。两个方向都查：建了没处理、处理了没建。
#    动态 id（`IDS_DOCK_OFF + i`）由下面的循环展开成五个 id；DLG_CANCEL 是对话框
#    自己的「关闭」，走通用命令处理，不算设置项，两边都不计。
$mk = $src.IndexOf("static void CreateSettingsPage(HWND h)")
$hm = $src.IndexOf("static void HandleSettingsCommand(HWND h, int id, int code)")
$he = $src.IndexOf("// ---------------------------------------------------------------- 对话框：消息处理")
if ($mk -lt 0 -or $hm -lt 0 -or $he -lt $hm) {
    $fail += "设置页函数找不到（CreateSettingsPage / HandleSettingsCommand 改名？）"
} else {
    $mkEnd = $src.IndexOf("static void InvalidateDlgChildren", $mk)
    if ($mkEnd -lt 0) { $mkEnd = $hm }
    $built = @([regex]::Matches($src.Substring($mk, $mkEnd - $mk),
                 'SettingsBtn\([^;\r\n]*?,\s*(IDS_[A-Z0-9_]+)\s*\)') |
               ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique)
    # 五枚贴边胶囊是循环建的（`IDS_DOCK_OFF + i`），正则只能看到基址，手工展开
    if ($src.Substring($mk, $mkEnd - $mk) -match 'IDS_DOCK_OFF \+ i') {
        $built += @('IDS_DOCK_OFF', 'IDS_DOCK_TOP', 'IDS_DOCK_LEFT',
                    'IDS_DOCK_RIGHT', 'IDS_DOCK_BOTTOM')
        $built = @($built | Sort-Object -Unique)
    }
    $done  = @([regex]::Matches($src.Substring($hm, $he - $hm),
                 'case\s+(IDS_[A-Z0-9_]+)\s*:') |
               ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique)
    if (-not $built.Count -or -not $done.Count) {
        $fail += "设置页扫描不到控件 id（建 $($built.Count) 个 / 处理 $($done.Count) 个）"
    } else {
        $noh = @($built | Where-Object { $done -notcontains $_ })
        $nob = @($done  | Where-Object { $built -notcontains $_ })
        if ($noh.Count) { $fail += "设置页控件建了但没行为（漏 case）: $($noh -join ' ')" }
        if ($nob.Count) { $fail += "设置页有 case 但控件不存在（陈旧 id）: $($nob -join ' ')" }
    }
}

# 11 撤销快照的读写同构：SnapSave 写进去的字段顺序与宽度，必须与 SnapLoad 读回来
#    的一一对应。两边都是手写字节流，改一边忘了另一边编译器不报——读短了是静默
#    截断，读长了是堆越界。宽度名字由 sizeof 派生（SZ_*），这里只比两侧用到的
#    名字序列（含 memcpy 与指针推进），顺序或宽度不一致当场红。
$up0 = $src.IndexOf('static BYTE *SnapSave(void)')
$up1 = $src.IndexOf('static void SnapPush(')
$up2 = $src.IndexOf('static void SnapLoad(')
$up3 = $src.IndexOf('static BOOL SnapStep(')
if ($up0 -lt 0 -or $up1 -lt $up0 -or $up2 -lt $up1 -or $up3 -lt $up2) {
    $fail += '撤销快照找不到（SnapSave / SnapPush / SnapLoad / SnapStep 改名？）'
} else {
    $tok = { param($t) @([regex]::Matches($t, '\bSZ_[A-Z_]+\b|\bMAX_PATH\b') |
                        ForEach-Object { $_.Value }) }
    $wb = $src.Substring($up0, $up1 - $up0)
    $rb = $src.Substring($up2, $up3 - $up2)
    $wi = $wb.IndexOf('memcpy'); $ri = $rb.IndexOf('memcpy')
    if ($wi -lt 0 -or $ri -lt 0) {
        $fail += '撤销快照扫描不到 memcpy（结构变了？）'
    } else {
        # 只比 memcpy 之后的宽度名序列（前面的算长表达式是同一个列表的另一遍）
        $w = & $tok $wb.Substring($wi)
        $r = & $tok $rb.Substring($ri)
        if (($w -join ' ') -ne ($r -join ' ')) {
            $fail += "撤销快照读写不同构：写[$($w -join ' ')] 读[$($r -join ' ')]"
        }
        # 算长表达式必须把写进快照的每种宽度都算上，否则分配短一截 = 堆越界
        $sizeLine = [regex]::Match($wb, 'int size = [^;]+;').Value
        foreach ($n in @($w | Sort-Object -Unique)) {
            if ($sizeLine -notmatch "\b$n\b") { $fail += "撤销快照算长表达式漏了 $n（分配会短一截）" }
        }
        # 宽度必须是 SZ_* 定义表里的成员：把两端同时改成字面量 4，两侧仍然「同构」，
        # 但尺寸的真源头从 sizeof 退化成两份抄写——这正是这条不变量要防的东西
        $szDefs = @([regex]::Matches($src, '(?m)^#define\s+(SZ_[A-Z_]+)\s') | ForEach-Object { $_.Groups[1].Value })
        foreach ($n in @($w | Sort-Object -Unique)) {
            if ($szDefs -notcontains $n) { $fail += "撤销快照用了不在 SZ_ 定义表里的宽度 $n" }
        }
        # 反方向也要：算长里出现、快照里没写的宽度，说明某一侧悄悄换成了字面量
        foreach ($n in @((& $tok $sizeLine) | Sort-Object -Unique)) {
            if ($w -notcontains $n) { $fail += "撤销快照算长含 $n 但没写进快照（或写的时候换了字面量）" }
        }
    }
}

# 13 前置声明集中：单编译单元里，前面的段要调后面的段只能靠前置声明（C 的硬
#    要求）。它是唯一的「反向依赖」渠道，所以必须只住在「跨段契约」段里：散在
#    各处的声明让「谁提前使上了谁」无法在一处读完，新声明也容易绕开评审。
$cd0 = $src.IndexOf('// ---------------------------------------------------------------- 跨段契约')
$cd1 = $src.IndexOf('// ---------------------------------------------------------------- 工具')
if ($cd0 -lt 0 -or $cd1 -lt $cd0) {
    $fail += '跨段契约段找不到（段名改了？同步改 ARCHITECTURE.md 第 2 节与这里）'
} else {
    $stray = @()
    foreach ($m in [regex]::Matches($src, '(?m)^static\s+[\w\*]+\s+\w+\s*\([^;{}\r\n]*\)\s*;')) {
        if ($m.Index -lt $cd0 -or $m.Index -ge $cd1) {
            $line = ($src.Substring(0, $m.Index) -split "`n").Count
            $stray += "L$line $($m.Value.Trim())"
        }
    }
    if ($stray.Count) { $fail += "前置声明必须只在「跨段契约」段，以下在别处: $($stray -join ' | ')" }

    # 12b 契约段内不重复：同名声明两份，改签名时只改到一份的概率是 1/2。
    # 13b 它不影响编译（C 容忍重复同形声明），所以只能靠机器盯
    $cdBody = $src.Substring($cd0, $cd1 - $cd0)
    $declNames = [regex]::Matches($cdBody, '(?m)^static\s+[\w\*]+\s+(\w+)\s*\(') |
                 ForEach-Object { $_.Groups[1].Value }
    foreach ($dup in ($declNames | Group-Object | Where-Object Count -gt 1)) {
        $fail += "跨段契约段重复声明: $($dup.Name) x$($dup.Count)"
    }

    # 13c 契约段只放声明：段头写着「只保留前置声明」，但函数体曾经就住在下面
    #     （SyncAndSave/CloseToTray/ExitApp）——想找「谁提前用上后面的段」的人，
    #     会先读到三段业务代码，然后再也不敢相信这段只装契约。
    #     本仓的函数体开括号总在行首（不留 K&R 风格），所以列 0 的 `{` 就是函数体
    foreach ($m in [regex]::Matches($cdBody, '(?m)^\{')) {
        $line = ($src.Substring(0, $cd0 + $m.Index) -split "`n").Count
        $fail += "L$line 跨段契约段里出现函数体（只放前置声明，实现回自己的段）"
    }
}

# 14 构建开关单一来源：产品的编译/链接命令行只住在 build.ps1。它曾经有三份副本
#    （本地 build.bat、CI 的 run: 块、README），改一处另两处静默不变——最坑的是
#    /D CLAUNCH_NOCRT 一类开关：少了它就能把无 CRT 二进制变回带 CRT，而 CI 只
#    查导入表，未必能看出「本地装的和 CI 审的不是同一个东西」的能力差异。
$root = Split-Path $PSScriptRoot -Parent
$wf = Join-Path $root '.github/workflows/build.yml'
if (!(Test-Path $wf)) {
    $fail += '找不到 .github/workflows/build.yml（构建 SSOT 断言需要它）'
} else {
    $w = [IO.File]::ReadAllText($wf)
    if ($w -notmatch '(?m)^\s*run:\s*\./tests/gate\.ps1\s+-NoReal\s*$') {
        $fail += 'CI 必须经 tests/gate.ps1 -NoReal 执行提交前门禁'
    }
    if ($w -match '(?m)^\s*(cl|ml64)\s') { $fail += 'workflow 里出现了手写编译命令行（应只调 build.ps1）' }
}
# 扫全部源码与文档（不调 git：这条判定只关心「仓里有没有第二份命令行」，
# 而不在于它是否被提交；顺带让本脚本能在任意副本目录里跑，canary 才能隔离运行）
$srcFiles = Get-ChildItem -Path $root -Recurse -File -Include *.md, *.yml, *.ps1, *.c |
            Where-Object { $_.FullName -notmatch '\\\.git\\' }
foreach ($f in $srcFiles) {
    $rel = $f.FullName.Substring($root.Length + 1).Replace('\', '/')
    if ($rel -eq 'build.ps1') { continue }
    $body = [IO.File]::ReadAllText($f.FullName)
    # 只打「真的可以粘进终端的命令行」，不打散文里提到开关的注释
    if ($body -match '(?m)^\s*(cl|ml64)\s+.*?(/link|/c\s)') {
        $fail += "$rel 里抄了一份编译命令行（开关只该在 build.ps1）"
    }
}

# 16 区域判据单一来源：光标落点属于侧栏/网格/标题栏的判断只住在布局段的
#    InSidebar/InGridArea/DropGroupAt（GroupAt/CellAt 是它们的底）。这两条判据
#    曾在内部拖动、外部拖放、右键、滚轮五处各抄一遍：改一处就有一处“光标算在
#    网格区”与另一处不一致，表现为落点高亮、右键菜单、滚轮去向各说各一套
$layStart = $src.IndexOf('// ---------------------------------------------------------------- 布局')
if ($layStart -lt 0) {
    $fail += '布局段找不到（段名改了？同步改 ARCHITECTURE.md 第 2 节与这里）'
} else {
    $layEnd = $src.IndexOf('// ----------------------------------------------------------------', $layStart + 10)
    foreach ($m in [regex]::Matches($src, '\b(?:p|pt)\.x\s*[<>]=?\s*g_sideW')) {
        if ($m.Index -lt $layStart -or $m.Index -ge $layEnd) {
            $line = ($src.Substring(0, $m.Index) -split "`n").Count
            $fail += "L$line 手写区域判据（应用 InSidebar/InGridArea/DropGroupAt）: $($m.Value)"
        }
    }
}

# 15 单行文字绘制单一入口：选字体/透明底/单行标志/颜色这四件套曾经在十几处各写
#    一遍（漏一件就是白底或换行），收进绘制段的 DrawText1。只留两个例外：格子
#    标签（每格一次 SelectObject 不值得）与设置页“量宽再画提示”（量宽与画字必须
#    同一字体，DrawText1 用完即还原）。例外处必须紧跟着注释标明
$dt = [regex]::Match($src, 'static void DrawText1\(')
if (!$dt.Success) {
    $fail += '绘制段找不到 DrawText1（单行文字的唯一入口被删了？）'
} else {
    $dtEnd = $src.IndexOf("`n}", $dt.Index)
    if ($src -match '\bDrawCenteredText\s*\(') {
        $fail += '出现 DrawCenteredText：它已被 DrawText1 取代，不许新旧并存'
    }
    foreach ($pat in @('SetBkMode\(dc, TRANSPARENT\)', 'DT_VCENTER')) {
        foreach ($m in [regex]::Matches($src, $pat)) {
            if ($m.Index -ge $dt.Index -and $m.Index -lt $dtEnd) { continue }
            $line = ($src.Substring(0, $m.Index) -split "`n").Count
            $ctx  = ($src.Substring(0, $m.Index) -split "`n")[([Math]::Max(0, $line - 16))..($line - 1)] -join "`n"
            if ($ctx -notmatch '例外：') {
                $fail += "L$line 手写单行文字绘制（应用 DrawText1；确需自选字体就就近写「例外：」并说明理由）"
            }
        }
    }
}

# 17 窗口不透明度单一入口：g_alpha 是唯一所有者，落到窗口只经 ApplyAlpha。
#    从前六处各写一遍 SetLayeredWindowAttributes，其中两处各自算 AlphaMax()，
#    于是 OnCreate 把窗口写成满不透明、状态里却是 0 的不一致活了下来
$aa = [regex]::Match($src, 'static void ApplyAlpha\(')
if (!$aa.Success) {
    $fail += '显示段找不到 ApplyAlpha（窗口不透明度的唯一写入口被删了？）'
} else {
    $aaEnd = $src.IndexOf("`n}", $aa.Index)
    foreach ($m in [regex]::Matches($src, 'SetLayeredWindowAttributes\s*\(')) {
        if ($m.Index -ge $aa.Index -and $m.Index -lt $aaEnd) { continue }
        $line = ($src.Substring(0, $m.Index) -split "`n").Count
        $fail += "L$line 手写窗口不透明度（应用 ApplyAlpha；真需要就扩它，别在旁边再写一份）"
    }
}

# 18 探针清单与文件同步：tests/run.ps1 的 $probes 是「哪几个探针进 CI」的唯一事实源。
#    新增一个 tests/xxx.c 却忘了登记，它就永不运行——比没有探针更糟：门禁依旧全绿。
$runPs1 = Get-Content 'tests/run.ps1' -Raw
$pm = [regex]::Match($runPs1, '\$probes\s*=\s*@\(([^)]*)\)')
if (!$pm.Success) {
    $fail += 'tests/run.ps1 里找不到 $probes 清单（门禁的唯一事实源）'
} else {
    $listed = @([regex]::Matches($pm.Groups[1].Value, "'([^']+)'") | ForEach-Object { $_.Groups[1].Value })
    $files  = @(Get-ChildItem 'tests' -Filter *.c | ForEach-Object { $_.BaseName })
    foreach ($f in $files) {
        if ($listed -notcontains $f) { $fail += "tests/$f.c 没登记进 tests/run.ps1 的 `$probes：探针永不运行" }
    }
    foreach ($l in $listed) {
        if ($files -notcontains $l) { $fail += "tests/run.ps1 列了 $l，但 tests/$l.c 不存在" }
    }
}

# 19 ADR 引用必须落地：BACKLOG/ARCHITECTURE 里写的 `ADR-NNN` 指向 docs/DECISIONS.md 的决策记录。
#    背景：这个仓库已经两次出现「引用了一个不存在的 ADR」（ADR-007 与 ADR-023/024），
#    读者跳过去发现空——决策记录断链就是 SSOT 漏洞。
$decisions = Get-Content 'docs/DECISIONS.md' -Raw
$defined = @([regex]::Matches($decisions, '(?m)^## ADR-(\d+)') | ForEach-Object { [int]$_.Groups[1].Value })
if ($defined.Count -eq 0) { $fail += 'docs/DECISIONS.md 里没解析出任何 ADR 定义' }
# 19b 一个决策一个号：同号两条 ADR 就是同一个决策的两份记录，早晚分歧（ADR-021/024
#     实测过：改了函数签名只跟着新写的那份改，旧那份静默变成假话）。作废时留墓碑，不重编。
foreach ($d in @($defined | Group-Object | Where-Object { $_.Count -gt 1 })) {
    $fail += "docs/DECISIONS.md 里 ADR-$('{0:000}' -f [int]$d.Name) 出现了 $($d.Count) 次（一个决策一个号，作废的留墓碑）"
}
foreach ($doc in 'docs/BACKLOG.md', 'docs/ARCHITECTURE.md', 'README.md', 'README.en.md') {
    if (!(Test-Path $doc)) { continue }
    $raw = Get-Content $doc -Raw
    foreach ($m in [regex]::Matches($raw, 'ADR-(\d+)')) {
        $n = [int]$m.Groups[1].Value
        if ($defined -notcontains $n) {
            $line = ($raw.Substring(0, $m.Index) -split "`n").Count
            $fail += "$doc L$line 引用了不存在的 ADR-$('{0:000}' -f $n)（在 docs/DECISIONS.md 补写，或改引用）"
        }
    }
}

# 20 面板唤醒单一收尾：带「显示」命令的 `ShowWindow(g_hwnd, ...)` 与 `StartFadeIn()` 都只允许
#    出现在 `ShowPanel()` 里。四条唤醒路径（热键/贴边/拖放兜底/钩子）曾各写一遍「显示 +
#    淡入 + 重启心跳」，漏一处就是面板弹出来三秒后自己消失。SW_HIDE 不在此列（隐藏另有出口）。
$sp = [regex]::Match($src, 'static void ShowPanel\(')
if (!$sp.Success) {
    $fail += '显示段找不到 ShowPanel（面板唤醒的唯一收尾被删了？）'
} else {
    $spEnd = $src.IndexOf("`n}", $sp.Index)
    foreach ($m in [regex]::Matches($src, 'ShowWindow\s*\(\s*g_hwnd\s*,\s*(\w+)')) {
        if ($m.Groups[1].Value -eq 'SW_HIDE') { continue }   # 隐藏另有出口（BeginHide/OnDestroy）
        if ($m.Index -ge $sp.Index -and $m.Index -lt $spEnd) { continue }
        $line = ($src.Substring(0, $m.Index) -split "`n").Count
        $fail += "L$line 自己写面板显示（应用 ShowPanel，否则淡入/隐藏心跳会漏）"
    }

    # 20b 唤醒前置：热键自愈 / 注册拖放目标 / 失效清理都是幂等且只在唤醒时该发生的事。
    #     调用方各写一遍的后果不是“多跑一次”，而是**某条路径漏写**：拖放与钩子唤醒
    #     曾经不注册 OLE 目标，首次由它们唤醒时面板根本接不住拖放。
    foreach ($m in [regex]::Matches($src, '\b(?:HotkeyRetry|WakePrune)\s*\(\s*\)|InitOleDrop\s*\(\s*g_hwnd\s*\)')) {
        if ($m.Index -ge $sp.Index -and $m.Index -lt $spEnd) { continue }
        $line = ($src.Substring(0, $m.Index) -split "`n").Count
        $fail += "L$line 唤醒前置（$($m.Value)）不在 ShowPanel 里（四条唤醒路径会各漏一条）"
    }
    foreach ($m in [regex]::Matches($src, '(?<!static void )StartFadeIn\s*\(\s*\)')) {
        if ($m.Index -ge $sp.Index -and $m.Index -lt $spEnd) { continue }
        $line = ($src.Substring(0, $m.Index) -split "`n").Count
        $fail += "L$line 直接调 StartFadeIn（淡入只经 ShowPanel，否则心跳不跟）"
    }
}

# 21 不变量清单与实现同步：ARCHITECTURE.md 第 4 节的编号列表 == 本文件里 `# <n>` 形式的检查编号。
#    单向不够：只在本文件加一条检查却不写进文档，后来者读文档就不知道有这条约束；
#    文档写了却没实现就是假承诺。不变量 17 曾被追加到文件末尾、列表断成 1..16，
#    就是这么漏的——一批绿字面下藏着一个没人知道的约束。
$docNums = @([regex]::Matches((Get-Content 'docs/ARCHITECTURE.md' -Raw), '(?m)^(\d{1,2})\. ') |
             ForEach-Object { [int]$_.Groups[1].Value } | Sort-Object -Unique)
. (Join-Path $PSScriptRoot 'invnums.ps1')
# 编号解析只有一处（docs/invnums.ps1）：R102 里两份解析器各写一条正则，59/60 一起漏掉、
# 两边都报绿。这里顺带查“第二种头部写法”——接受两种写法就等于两份口径。
$invSet = Get-InvariantNumbers -Path $PSCommandPath
$implNums = @($invSet.Nums | ForEach-Object { [int]($_ -replace '[a-z]$', '') } | Sort-Object -Unique)
foreach ($a in $invSet.Aliens) {
    $fail += "不变量头部用了第二种写法（只认行首 # NN 标题）：$a"
}
if ($docNums.Count -eq 0 -or $implNums.Count -eq 0) {
    $fail += "不变量清单解析为空（doc=$($docNums.Count) impl=$($implNums.Count)）"
} else {
    foreach ($n in $implNums) {
        if ($docNums -notcontains $n) { $fail += "不变量 $n 已实现但没写进 ARCHITECTURE 第 4 节（读者看不到这条约束）" }
    }
    foreach ($n in $docNums) {
        if ($implNums -notcontains $n) { $fail += "ARCHITECTURE 第 4 节写了不变量 $n，但本文件里没有对应检查（假承诺）" }
    }
}

# 22 术语表与代码同步：docs/GLOSSARY.md 反引号里的标识符必须在 claunch.c 里真实存在。
#    术语表的作用是「概念 → 唯一标识符」：写个不存在的名字就成了幻觉，后来者按它
#    找不到实现，就会另起一个平行实现（正是术语表要治的病）。
$gloss = 'docs/GLOSSARY.md'
if (-not (Test-Path $gloss)) {
    $fail += '缺少 docs/GLOSSARY.md：概念到标识符的唯一来源'
} else {
    $toks = @([regex]::Matches((Get-Content $gloss -Raw), '`([^`]+)`') |
              ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique |
              Where-Object { $_ -match '^[A-Za-z_][A-Za-z0-9_]*$' })
    if ($toks.Count -lt 20) { $fail += "GLOSSARY 只解析出 $($toks.Count) 个标识符（表格格式变了？）" }
    foreach ($t in $toks) {
        if ($src -notmatch "\b$([regex]::Escape($t))\b") {
            $fail += "GLOSSARY 里的标识符在代码里不存在: $t（改了名就同步术语表）"
        }
    }
}

# 58 清单与代码同步：docs/ARCHITECTURE.md 反引号里的标识符必须在真实文件/代码里存在。
#    GLOSSARY（22）与 MANUAL（28）早就有这条，唯独体量最大的清单没有——逐行取到 399 个
#    标识符。口径：带已知扩展名的按 Test-Path 核（裸文件名允许落在 docs/ 下），写
#    "file.c:NNN" 的还要求该文件确实有那么长；纯标识符要求出现 >=2 次（1 次多半是笔误）。
#    局部变量全带 d58 前缀：本文件会被 canary dot-source，$f/$t/$c/$m 是和别处共用的。
$d58Doc = 'docs/ARCHITECTURE.md'
if (-not (Test-Path $d58Doc)) {
    $fail += '缺少 docs/ARCHITECTURE.md：分段表与扩展手册的唯一来源'
} else {
    $d58Corpus = @($src)
    foreach ($d58G in @('tests\*', '*.ps1', 'docs\*.md')) {
        foreach ($d58F in @(Get-ChildItem $d58G -Include *.c, *.ps1, *.md -ErrorAction SilentlyContinue)) {
            $d58Corpus += Get-Content $d58F.FullName -Raw
        }
    }
    $d58Hay = $d58Corpus -join "`n"
    # 逐行取：整文件正则会因散文里落单的反引号把整段正文吞成一个「标识符」
    # （实测整文件 428、逐行 399，后者才是真的）。
    $d58All = New-Object System.Collections.Generic.List[string]
    # 用 Get-Content（PS 提供程序）而不是 [IO.File]：canary 的副本里 PS 的 $PWD 是副本，
    # 而 .NET 的当前目录仍是进程启动目录，[IO.File]::ReadAllLines('docs/…') 会读到没种雷的原文件。
    foreach ($d58Ln in @(Get-Content $d58Doc)) {
        foreach ($d58M in [regex]::Matches($d58Ln, '`([^`]+)`')) { $d58All.Add($d58M.Groups[1].Value) }
    }
    $d58Toks = @($d58All | Sort-Object -Unique | Where-Object { $_ -notmatch '\s' -and $_ -notmatch '[*…]' -and $_ -notmatch 'xxx' })
    if ($d58Toks.Count -lt 200) { $fail += "ARCHITECTURE 只解析出 $($d58Toks.Count) 个反引号标识符（格式变了？）" }
    foreach ($d58Tok in $d58Toks) {
        if ($d58Tok -match '^[\w][\w./-]*\.(c|asm|ps1|md):(\d+)$') {
            $d58Path = ($d58Tok -split ":")[0]; $d58Need = [int]$Matches[2]; $d58Real = $d58Path
            if (-not (Test-Path $d58Real)) { $d58Real = Join-Path 'docs' $d58Path }
            if (-not (Test-Path $d58Real)) {
                $fail += "ARCHITECTURE 里的文件不存在: $d58Path"
            } elseif (@(Get-Content $d58Real).Count -lt $d58Need) {
                $fail += "ARCHITECTURE 引用 $d58Path 的第 $d58Need 行，但该文件没这么长"
            }
        } elseif ($d58Tok -match '^[\w][\w./-]*\.(c|asm|ps1|md)$') {
            if (-not (Test-Path $d58Tok) -and -not (Test-Path (Join-Path 'docs' $d58Tok))) {
                $fail += "ARCHITECTURE 里的文件不存在: $d58Tok"
            }
        } elseif ($d58Tok -match '^[A-Za-z_]\w+$') {
            if (([regex]::Matches($d58Hay, "\b$([regex]::Escape($d58Tok))\b")).Count -lt 2) {
                $fail += "ARCHITECTURE 里的标识符只出现过一次（笔误？）: $d58Tok"
            }
        }
    }
}

# 23 窗口几何单一来源：`FitRectToWorkArea(RECT wa, x, y, w, h)` 收「想放哪 + 多大」，
#    返回唯一矩形。它曾是 in/out（收 `&wr`，调用方先自己摆 right/bottom），于是
#    四条定位路径各自维护一份矩形字段：SettleDocked 要写「先摆右边」的注释，
#    MoveToPoint 钳制后位置按新矩形走、SetWindowPos 却仍传旧宽高（面板大于工作区
#    时越界）。回到指针形参就是回到双份维护，故 `&` 实参出现即红。
if ($src -notmatch 'static RECT FitRectToWorkArea\s*\(\s*RECT\s+\w+\s*,') {
    $fail += '窗口几何助手 FitRectToWorkArea(RECT wa, x, y, w, h) 不见了（四条定位路径的唯一收进点）'
}
foreach ($m in [regex]::Matches($src, 'FitRectToWorkArea\s*\(\s*&')) {
    $line = ($src.Substring(0, $m.Index) -split "`n").Count
    $fail += "L$line FitRectToWorkArea 用指针形参（调用方又得在外部摆 right/bottom；传 x/y/w/h）"
}

# 24 命令行容量单一来源：命令行缓冲（CreateProcess 的 lpCommandLine、HKCU Run 里登记的
#    启动串、explorer /select 的参数）宽一律写 CMD_MAX；CMD_MAX 本身必须从 Item.path /
#    Item.args 的字段声明派生。从前四处各写一个手算值（MAX_PATH+208/+16/+4/+8），每个都是
#    「args 宽 192」的副本：字段一改宽，命令行就在别处静默截断，而 wfmt 写满即停不报错
#    ——截断后的命令行会去启动另一个程序。
$cmdDef = [regex]::Match($src, '(?m)^#define\s+CMD_MAX\s+([^\n]*)')
if (!$cmdDef.Success) {
    $fail += '命令行容量 CMD_MAX 不见了（命令行缓冲的唯一来源）'
} else {
    foreach ($f in 'path', 'args') {
        if ($cmdDef.Groups[1].Value -notmatch [regex]::Escape("ACNT(((Item *)0)->$f)")) {
            $fail += "CMD_MAX 没从 Item.$f 的字段声明派生（改了字段宽就跟不上）"
        }
    }
}
foreach ($m in [regex]::Matches($src, 'WCHAR\s+\w+\s*\[[^\]\r\n]*MAX_PATH\s*\+')) {
    $line = ($src.Substring(0, $m.Index) -split "`n").Count
    $fail += "L$line 手算命令行容量（写 CMD_MAX：它从 Item.path/args 派生）: $($m.Value.Trim())"
}

# 25 回执通道单一来源：`FlashMsg`（标题栏闪现，绘制原语）与 `TrayBalloon`（托盘气球）
#    只许在 `Notify` 体内被调用；面板可见性判据也只许写在那里。从前每个调用点自己决定
#    闪在哪，于是设置页（从托盘打开时面板是隐藏的）里点自启、改外观，回执全落在看不见
#    的标题栏上——「操作有反馈」在界面上等于没有。
$nm = [regex]::Match($src, 'static void Notify\s*\(\s*const WCHAR \*text\s*\)\s*\{([^}]*)\}')
if (-not $nm.Success) {
    $fail += '回执通道 Notify(text) 不见了：面板可见/隐藏的通道判据只剩这一处'
} else {
    if ($nm.Groups[1].Value -notmatch 'IsWindowVisible\s*\(\s*g_hwnd\s*\)') {
        $fail += 'Notify 里没有面板可见性判据（IsWindowVisible(g_hwnd)）：通道又回到各调用点自己记'
    }
    $b0 = $nm.Index; $b1 = $nm.Index + $nm.Length
    foreach ($f in 'FlashMsg', 'TrayBalloon') {
        foreach ($m in [regex]::Matches($src, "\b$f\s*\(")) {
            $line = ($src.Substring(0, $m.Index) -split "`n").Count
            $ls   = $src.LastIndexOf("`n", [Math]::Max(0, $m.Index - 1)) + 1
            if (($src.Substring($ls, $m.Index - $ls).Trim()) -match '^static\s+void$') { continue }
            if ($m.Index -ge $b0 -and $m.Index -lt $b1) { continue }      # Notify 体内
            $fail += "L$line 直接调 $f（回执一律走 Notify：它按面板可见性选通道）"
        }
    }
}

# 26 左键状态必须有真实状态兜底：`s_lbtnDown` 是钩子线程的本地镜像——只允许「写」，
#    读必须在 `LBtnHeld` 里（镜像 FALSE 直回，TRUE 时用 GetAsyncKeyState 核对）。
#    WH_MOUSE_LL 在 UAC 安全桌面收不到事件（本程序自己就有 runas 启动路径），漏掉一次
#    WM_LBUTTONUP 就把镜像永久钉在 TRUE，贴边/拖放掀出整条链失灵到下一次真点击。
$lm = [regex]::Match($src, 'static BOOL LBtnHeld\s*\(\s*void\s*\)\s*\{([^}]*)\}')
if (-not $lm.Success) {
    $fail += 'LBtnHeld() 不见了：左键镜像的唯一核对点（漏掉的 WM_LBUTTONUP 得有人发现）'
} else {
    $l0 = $lm.Index; $l1 = $lm.Index + $lm.Length
    foreach ($m in [regex]::Matches($src, '\bs_lbtnDown\b')) {
        $line = ($src.Substring(0, $m.Index) -split "`n").Count
        $ls   = $src.LastIndexOf("`n", [Math]::Max(0, $m.Index - 1)) + 1
        $le   = $src.IndexOf("`n", $m.Index); if ($le -lt 0) { $le = $src.Length }
        $txt  = $src.Substring($ls, $le - $ls).Trim()
        if ($m.Index -ge $l0 -and $m.Index -lt $l1) { continue }     # LBtnHeld 体内
        if ($txt -match '^static ') { continue }                      # 变量声明
        if (($src.Substring($m.Index + 10, $le - $m.Index - 10)) -match '^\s*=') { continue }  # 写入
        $fail += "L$line 直接读 s_lbtnDown：读一律走 LBtnHeld（它用 GetAsyncKeyState 兑镜像）"
    }
}
# 26b 钩子线程先建消息队列再装钩：反过来则 PostThreadMessage(WM_QUIT) 无处可落，
#     线程等不到退出、底下的 UnhookWindowsHookEx 也跟着不执行（见 HookThread 注释）。
$peek = $src.IndexOf('PeekMessageW(&msg, NULL, WM_USER, WM_USER, PM_NOREMOVE)')
$hook = $src.IndexOf('g_hook = SetWindowsHookExW(')
if ($peek -lt 0 -or $hook -lt 0) {
    $fail += 'HookThread 的建队列/装钩两步找不齐（PeekMessageW 或 SetWindowsHookExW 不在了）'
} elseif ($peek -gt $hook) {
    $fail += 'HookThread 先 SetWindowsHookExW 后建消息队列：退出信号无处落，线程退不了、钩也不解'
}

# 27 配置字段转义成对：`kEsc` 是唯一来源——`EscField` 按表编码、`UnescField` 按同一张表解码。
#    从前写侧把 '|' 直接改成 '_'（用户参数里的竖线被静默篡改，读不回来）；修法是
#    转义往返，于是风险变成“编码改了忘了解码”——两张表各写一遍就会存得进读不回。
#    '|' 字面量也只许出现在切字段/编码/解码三处：别处手写分隔符就是分、合各记一次。
#    CR/LF 也必须在表里：一字段一行是这个格式唯一的硬约束，写侧不守就是条目被拆两行
#    （后半截成孤儿行，下次落盘永久抹掉）。粘一列路径就带进这种字符
$km = [regex]::Match($src, 'kEsc\[\]\s*=[^;]*;')
if (-not $km.Success -or $km.Value -notmatch '%7C' -or $km.Value -notmatch '%25' -or
    $km.Value -notmatch '%0D' -or $km.Value -notmatch '%0A') {
    $fail += '转义表 kEsc 不完整（| % CR LF 四项都要编码：少 CR/LF 就是字段能破行）'
}
$spans = @()
if ($km.Success) { $spans += ,@($km.Index, ($km.Index + $km.Length)) }   # 表本身就在写 '|'
foreach ($f in 'SplitField', 'EscField', 'UnescField') {
    $m = [regex]::Match($src, "\b$f\s*\([^;]*?\)\s*\{")
    if (-not $m.Success) { $fail += "$f 不见了：转义/切字段的唯一实现点" ; continue }
    $e = $src.IndexOf("`n}", $m.Index)
    $spans += ,@($m.Index, ($(if ($e -lt 0) { $src.Length } else { $e })))
}
foreach ($m in [regex]::Matches($src, "L'\|'")) {
    $line = ($src.Substring(0, $m.Index) -split "`n").Count
    $ls   = $src.LastIndexOf("`n", [Math]::Max(0, $m.Index - 1)) + 1
    $le   = $src.IndexOf("`n", $m.Index); if ($le -lt 0) { $le = $src.Length }
    $txt  = $src.Substring($ls, $le - $ls).Trim()
    if ($txt.StartsWith('//') -or $txt.StartsWith('*')) { continue }   # 注释里说清楚是好事
    $in = $false
    foreach ($s in $spans) { if ($m.Index -ge $s[0] -and $m.Index -lt $s[1]) { $in = $true } }
    if (-not $in) { $fail += "L$line 别处手写了 '|' 分隔符：切成/拼行只走 SplitField / EscField" }
}
foreach ($f in 'EscField', 'UnescField') {
    $m = [regex]::Match($src, "static [A-Za-z *]+\s+$f\s*\([^)]*\)\s*\{([^}]*)\}")
    if (-not $m.Success) { continue }
    if ($m.Groups[1].Value -notmatch '\.code') { $fail += "$f 没拿表里的 .code 做编码/解码：编码/解码各记一遍就补出存得进读不回的坑" }
}

# 28 人工验证清单不得悬空：`docs/MANUAL.md` 里反引号中的标识符必须在代码里真存在，
#    且清单不能川。这份清单装的是「CI 测得了、只能人手验」的断言；写个不存在的
#    函数名，后来者照着步骤失败时会去查一个不存在的实现（与 22 同一类病）。
$man = 'docs/MANUAL.md'
if (-not (Test-Path $man)) {
    $fail += '缺少 docs/MANUAL.md：CI 覆盖不到的断言要有人负责验'
} else {
    $mt = Get-Content $man -Raw
    $mtoks = @([regex]::Matches($mt, '`([^`]+)`') |
               ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique |
               Where-Object { $_ -match '^[A-Za-z_][A-Za-z0-9_]*$' })
    if ($mtoks.Count -lt 5) { $fail += "MANUAL.md 只解析出 $($mtoks.Count) 个标识符（清单被删空了？）" }
    foreach ($t in $mtoks) {
        if ($src -notmatch "\b$([regex]::Escape($t))\b") {
            $fail += "MANUAL.md 里的标识符在代码里不存在: $t（清单指错了地方）"
        }
    }
}

# 29 读不懂的配置不裸覆盖：LoadConfig 真读到了行、却一个分组/条目都没解析出来（UTF-16 存错、
#    ANSI 乱码、格式改过），随后的保存会拿默认值整体覆盖——原文必须先进 claunch.bak，
#    且备份不覆盖已有备份（坏文件开十次只留最早那次的原样）。换尾名必须走 IniSibling：
#    它要求尾名与 ini 名等长（否则换名换到了另一个目录），两边各写一份就会漂。
$mIni = [regex]::Match($src, '#define\s+ININAME\s+L"([^"]+)"')
$mTmp = [regex]::Match($src, '#define\s+TMPNAME\s+L"([^"]+)"')
$mBak = [regex]::Match($src, '#define\s+BAKNAME\s+L"([^"]+)"')
if (-not ($mIni.Success -and $mTmp.Success -and $mBak.Success)) {
    $fail += 'ININAME/TMPNAME/BAKNAME 三个文件名必须都定义（原子写/备份都靠换尾名）'
} else {
    foreach ($m in @($mTmp, $mBak)) {
        if ($m.Groups[1].Value.Length -ne $mIni.Groups[1].Value.Length) {
            $fail += "尾名 $($m.Groups[1].Value) 与 ini 名不等长：IniSibling 会拒绝换名，那一路径就静默失效"
        }
    }
}
if ($src -notmatch 'CopyFileW\(g_ini, bak, TRUE\)') {
    $fail += '读不懂的配置没留底，或备份会覆盖已有 .bak（没读懂≠删干净）'
}
if ($src -notmatch 'if \(\(lines > 0 && g_nGroups == 0 && g_nItems == 0\) \|\| dropped > 0\)') {
    $fail += '留底的判据变了：必须是「读到行但零分组零条目」或「装不下（超 MAX_GROUPS/MAX_ITEMS）」才备份'
}
if ($src -notmatch 'if \(AddGroup\(val\) < 0\) dropped\+\+') {
    $fail += '分组装不下（超 MAX_GROUPS）时没记进 dropped：超限部分会被下次保存永久削掉'
}
if (@([regex]::Matches($src, 'IniSibling\(')).Count -lt 3) {
    $fail += '换尾名没走 IniSibling（SaveConfig/备份各手写一份就会漂）'
}

# 30 可视带在内容坐标里只有一个上界：SlotLimit（屏幕末行往后一格）。绘制行上界、
#    CellAt/SlotAt 命中上界、键盘悬停末界三处共用——曾经三处各写 g_slots（屏幕容量）
#    当内容上界：一滚动，末行整行成死区，滚过 Rows() 拍后整个格子区一行都画不出来。
if ($src -notmatch 'static int SlotLimit\(void\)') {
    $fail += '没有 SlotLimit：可视带的内容坐标上界必须有唯一出处'
} else {
    if (@([regex]::Matches($src, 'vi < SlotLimit\(\)')).Count -lt 2) {
        $fail += 'SlotAt/CellAt 的命中上界没走 SlotLimit'
    }
    if ($src -notmatch 'row \* g_cols < SlotLimit\(\)') {
        $fail += 'PaintGrid 的行上界没走 SlotLimit'
    }
    if ($src -match 'vi < g_slots|a >= g_slots|row \* g_cols < g_slots') {
        $fail += '又有人拿屏幕容量 g_slots 当内容坐标上界了（滚动后会出现死区/空白）'
    }
    if ($src -notmatch 'int visLast = SlotLimit\(\) - 1') {
        $fail += '键盘悬停末界没走 SlotLimit'
    }
    if ($src -notmatch 'int view = Rows\(\) \* RowPitch\(\) - g_gap') {
        $fail += 'ScrollCellIntoView 的可见带高不是整行（g_ch - g_titleH 含零头，终点会落在半行上）'
    }
    if ($src -notmatch 'if \(g_pressCell >= 0 \|\| g_pressGroup >= 0\) \{\s*\r?\n\s*OnCaptureLost\(\);') {
        $fail += '拖动中 Esc 没走取消拖动（会启动淡出、松手照样换位）'
    }
}

# 31 探针必须“编译成功才算跑过”：run.ps1 编译前先删旧 exe。原先只判 exe 是否存在，
#    编译报错时上一次的二进制还在，于是坏源码照样报 PASS——门禁自己在说谎。
$rp = Join-Path $root 'tests/run.ps1'
if (!(Test-Path $rp)) {
    $fail += '找不到 tests/run.ps1（探针门禁本体）'
} else {
    $rb = [IO.File]::ReadAllText($rp)
    if ($rb -notmatch 'Remove-Item -LiteralPath \$exe') {
        $fail += 'run.ps1 编译前没删旧 exe：编译失败时会拿陈旧二进制报绿'
    }
    if ($rb -notmatch '\.ExitCode\s*-ne\s*0' -or $rb -notmatch 'Test-Path -LiteralPath \$exe -PathType Leaf') {
        $fail += 'run.ps1 必须检查编译退出码和探针产物'
    }
}
# 32 撤销快照必须带「分组滚动位」：删组会整体顺移 g_scrollMemo，快照漏存它，
#    Ctrl+Z 就回不到原样（切组停在前一个组的滚动位，看着像撤销没生效）。
if ($src -notmatch 'int size = 12 \+ MAX_GROUPS \* 4 \+') {
    $fail += '撤销快照长度没算上 g_scrollMemo（12 字节头后应是 MAX_GROUPS*4 的滚动位）'
}
if ($src -notmatch '\*\(int \*\)w = g_scrollMemo\[i\]; w \+= 4;') {
    $fail += 'SnapSave 没把 g_scrollMemo 写进快照'
}
if ($src -notmatch 'g_scrollMemo\[i\] = \*\(const int \*\)r; r \+= 4;') {
    $fail += 'SnapLoad 没从快照恢复 g_scrollMemo'
}
if ($src -notmatch 'g_scrollMemo\[g_nGroups\] = 0;') {
    $fail += 'AddGroup 没清零新组的滚动位（会继承删组顺移留下的尾巴）'
}
# 33 直启必须带工作目录：`CreateRun` 在调用方没给时回退到目标自己的目录，shell 兜底
#    也要带上同一个目录。继承我们的 CWD 是静默错结果——自启时 CWD 是 System32，
#    便携程序会在 System32 里找自己旁边的配置、`cmd /c x.bat` 的相对路径也会落错
if ($src -notmatch 'static const WCHAR \*DirOf\(') {
    $fail += '找不到 DirOf（目标目录的唯一算出点）'
}
if ($src -notmatch 'if \(!work\[0\]\) work = DirOf\(exe, dir, ACNT\(dir\)\);') {
    $fail += 'CreateRun 没回退到目标目录（子进程会继承我们的 CWD，自启时是 System32）'
}
if ($src -notmatch 'sd\[0\] \? sd : NULL, SW_SHOWNORMAL') {
    $fail += 'ShellExecuteW 兜底没带工作目录（lpDirectory 传了 NULL）'
}
# 34 撤销栈降级必须出声、且先断重做：`SnapSave` 失败是 OOM 下的降级路径，
#    两件事都不能少——(a) 断掉重做栈（否则 Ctrl+Y 把刚做的破坏性操作整个弹掉），
#    (b) 给一条回执（否则 Ctrl+Z 静默跳过一层，用户以为撤销撤多了）
if ($src -notmatch 'static void UndoPush\(void\)\r?\n\{\r?\n    BYTE \*b = SnapSave\(\);') {
    $fail += '找不到 UndoPush 的快照入口（函数被改名或结构变了）'
}
if ($src -notmatch 'SnapDropAll\(g_redo, &g_redoN\);\s*\r?\n\s*// 分配失败') {
    $fail += 'UndoPush 没在失败返回之前断掉重做栈（OOM 时 Ctrl+Y 会弹掉刚做的操作）'
}
if ($src -notmatch 'if \(!b\) \{ Notify\(') {
    $fail += '撤销栈降级没出声（SnapSave 失败必须通知：静默跳过一层比不能撤销更迷惑）'
}
# 35 e2e 必须量驻留资源：GDI/USER 对象数不随「显示→隐藏→换主题」增长。这类泄漏
#    只会静默变多（几百次唤出后画不出帧、图标变空白），没有哪一步会报错——所以
#    它只能靠“每轮都跑”的实测守住。删掉那段断言等于把这条约束静默回退成无人看管
$e2e = Get-Content 'tests/e2e.ps1' -Raw
# 71 程序按 exe 位置寻找配置，外观重启必须使用临时副本。
if ($e2e -match '(?im)Start-Process\s+(?:-FilePath\s+)?\$Exe\s+-ArgumentList' -or
    $e2e -notmatch 'Invoke-Exit \$dst ''自定义主题''') {
    $fail += '外观重启必须使用临时副本'
}
if ($e2e -notmatch 'GetGuiResources\(\$lp\.Handle, 0\)') {
    $fail += 'e2e 不再量 GDI 对象数（驻留泄漏无人看着）'
}
if ($e2e -notmatch "GDI 对象多出") {
    $fail += 'e2e 量的 GDI 增长没有断言（只打印不断言一样是盲的）'
}
if ($e2e -notmatch '驻留不泄漏') {
    $fail += 'e2e 绿字里不再包含「驻留不泄漏」——这一场景被拆了'
}

# 36 「注册得上」与「能给用户注」是两条规则，两个入口都得问 HotkeyRisky：捕获框拦的是
#    手误（控制+字母键肌肉记忆），LoadConfig 拦的是已经写进文件的那种组合（旧版本写的、
#    手改的）。只拦一个都能把 Ctrl+C 变成全局热键：系统把它从**所有**程序手里抽走，
#    而面板还藏在托盘里，用户根本想不到是启动器干的
if ($src -notmatch 'if \(HotkeyRisky\(mods, vk\)\)') {
    $fail += '捕获框不再拒「各程序常用」组合（Ctrl+C 能被子误注成全局热键）'
}
if ($src -notmatch 'HotkeyOk\(mm, vv\) && !HotkeyRisky\(mm, vv\)') {
    $fail += '读 ini 不再拒危险组合（手改配置或旧版本写的组合照旧生效）'
}
# 36 模态期两扇窗双向互斥：主面板与设置页可以同时在屏上，而属性/外观/热键这三个
#    模态框都只遮住自己的 owner。不遮另一扇时，它照样能点（外观框开着还能去设置页
#    换主题），而两个框落地时写的是整份字段（外观框写全 17 个颜色 + 不透明度），
#    于是刚改的就被盖回去，全程一声不响。两条断言：模态建窗只能走 RunModal（新盖的
#    框才会自动继承互斥），且它确实把另一扇禁/放成对
$modalCalls = @([regex]::Matches($src, '= CreateCenteredPopup\(')).Count
if ($modalCalls -ne 2) {
    $fail += "CreateCenteredPopup 调用点 $modalCalls 处（应为 2：RunModal + 设置页）——新模态框绕开 RunModal 就没有互斥"
}
if ($src -notmatch 'HWND other = \(owner == g_hwnd\)' -or
    $src -notmatch 'IsWindow\(other\)\) EnableWindow\(other, FALSE\)' -or
    $src -notmatch 'IsWindow\(other\)\) EnableWindow\(other, TRUE\)') {
    $fail += 'RunModal 不再成对禁/放另一扇窗（模态期间另一扇可点：外观框会把它这期间的改动盖回去）'
}
# 37 拖面板贴边改的是 g_dock 本身，而「贴边唤出」的选中态是绘制出来的（PillOn），
#    不会跟变量走。设置页开着（它非模态，面板一直能用）时把标题栏拖到屏幕边缘，
#    磁盘上已是 Dock=1、胶囊还停在旧选中，两套说法维持到下次打开设置页
$dockBody = [regex]::Match($src, '(?s)static void SettleDocked\(void\)\s*(.*?)\r?\n\}').Groups[1].Value
if ($dockBody -notmatch 'RefreshSettings\(\)') {
    $fail += 'SettleDocked 改 g_dock 后未刷新设置页胶囊'
}
# 38 模态框按 owner 居中摆：面板贴边停靠又很短时（贴下沿、几条）owner 中心就在屏幕下
#    三分之一，算出来的框会压到任务栏下面/屏幕外——底下那排按钮点不到。小屏实测右 94px /
#    下 79px。收边必须过 FitRectToWorkArea（面板自己也是这么收的）
$popBody = [regex]::Match($src, '(?s)static HWND CreateCenteredPopup\(.*?\r?\n\}').Value
if ($popBody -notmatch 'FitRectToWorkArea\(') {
    $fail += 'CreateCenteredPopup 没把居中后的框收进工作区（面板贴边时框会出屏）'
}
# 39 标题栏菜单把「重做」嵌在「有撤销」里：撤销到底后 g_undoN==0 而 g_redoN==1，
#    这一项就没了（同一时刻格子弹的菜单里还有）。两项必须各自独立判断，缩进也得同级——
#    同一张菜单里两个 &R 还争一个助记符（格子属性/重做），后者永远选不到
$tmBody = [regex]::Match($src, '(?s)static void ShowTitleMenu\(void\)\s*(.*?)\r?\n\}').Groups[1].Value
if ($tmBody -notmatch '(?m)^ {4}if \(g_undoN\) AppendMenuW\(m, MF_STRING, IDM_UNDO' -or
    $tmBody -notmatch '(?m)^ {4}if \(g_redoN\) AppendMenuW\(m, MF_STRING, IDM_REDO') {
    $fail += 'ShowTitleMenu 的撤销/重做不再同级独立判断（撤销到底后菜单里没有重做）'
}
$cmBody = [regex]::Match($src, '(?s)static void ShowCellMenu\(int vi\)\s*(.*?)\r?\n\}').Groups[1].Value
$mnem = [regex]::Matches($cmBody, 'IDM_\w+, L"[^"]*?\(&([A-Za-z])\)') | ForEach-Object { $_.Groups[1].Value.ToUpper() }
$dup = $mnem | Group-Object | Where-Object { $_.Count -gt 1 }
if ($dup) {
    $fail += ('格子菜单助记符重复：' + ($dup | ForEach-Object { '&' + $_.Name }) -join ' ')
}
# 40 热键唤出时鼠标常常不在面板上，g_hoverCell 是 -1。方向键分支原来把 c=-1 归一成 0
#    后立刻 nc=c-1=-1 撞上越界返回：左/上按了没反应，右/下还跳过第 0 格，而回车只启动
#    悬停格——键盘完全没法从零起步（同一段里的 Home/End/翻页却能，所以这是不一致，
#    不是设计）。断言只认顺序：「无悬停只建立不多走」那份赋值必须在越界返回之前
$kbBody = [regex]::Match($src, '(?s)static void OnKeyDown\(WPARAM w\)\s*(.*?)\r?\n\}').Groups[1].Value
$iFresh = $kbBody.IndexOf('if (fresh) nc = 0;')
$iBound = $kbBody.IndexOf('if (nc < 0 || nc > navMax) return;')
if ($iFresh -lt 0 -or $iBound -lt 0 -or $iFresh -gt $iBound) {
    $fail += '方向键分支不再把“无悬停”落成第 0 格（或落点写在越界返回之后）：键盘不能从零起步'
}
# 41 键盘自动重复 30ms 一发，而面板要等新进程抢焦点（或移出自动隐藏）才收起：实测按住
#    回车 400ms 把同一格开了 4 次。LaunchView 必须对“同一格 + 600ms”去抖；换格不受
#    限制，否则“方向键选下一个再回车”这种正常连操会被逮住
$lvBody = [regex]::Match($src, '(?s)static void LaunchView\(int vi\)\s*(.*?)\r?\n\}').Groups[1].Value
if ($lvBody -notmatch 'vi == lastVi' -or $lvBody -notmatch 'lastVi = vi' -or
    $lvBody -notmatch 'lastAt = now') {
    $fail += 'LaunchView 没有同一格的启动去抖（按住回车/数字键会把同一个程序开两遍）'
}
# 42 NameFromPath 剥完什么都不剩时必须退回路径：拖进盘根（"C:\"）或尾随分隔符
#    （"C:\a\"）的项目，名字段为空——面板上就是一格没字的砖，图标还在、
#    悬停文字变成“ · 常用”。兜底必须写在 NameFromPath 里（唯一取名处），
#    不许分叉到各调用方去各自补
$nfBody = [regex]::Match($src, '(?s)static void NameFromPath\(const WCHAR \*path, WCHAR \*out, int cch\)\s*\{(.*?)\r?\n\}').Groups[1].Value
if ($nfBody -notmatch 'if \(!out\[0\]\) \{' -or $nfBody -notmatch 'out\[--m\] = 0') {
    $fail += 'NameFromPath 缺“空名字退回路径”的兜底（盘根/尾随分隔符会变成无名格子）'
}
# 43 不变量 42 管的是“从路径取名”这个函数，而配置里 N= 是可手改成空的：那类条目
#    的路径是好的、名字却空，仍然是一格没字的砖。条目文字只有一个入口 ItemSetText
#    （新建/换目标/粘贴/ini 读入四处都过它），兜底要落在那里——不许各调用方各自补。
#    分组名同理：G0= 空一个，页签就看不见，点了也不知在哪页
$istBody = [regex]::Match($src, '(?s)static void ItemSetText\(Item \*it.*?\r?\n\}').Value
if ($istBody -notmatch 'if \(!it->name\[0\] && it->path\[0\]\) NameFromPath') {
    $fail += 'ItemSetText 没有“有路径却没名字就取路径名”的兜底（手改配置 N= 留空会成无名格子）'
}
$gsnBody = [regex]::Match($src, '(?s)static void GroupSetName\(int gi, const WCHAR \*name\)\s*\{(.*?)\r?\n\}').Groups[1].Value
if ($gsnBody -notmatch 'L"未命名"') {
    $fail += 'GroupSetName 允许空分组名（G0= 留空就是一个看不见的页签）'
}
# 44 滚位备忘录 g_scrollMemo 按分组号存“这一组上次看到哪”。删组那条路已经搬了
#    memo（R？的注释写着“否则剩下的组全继承邻组的滚动位置”），拖动排序却只搬
#    g_groups——同一个坑的另一半：排完序两组就互换了滚动位置，切组时跳到别人的位置
$mgBody = [regex]::Match($src, '(?s)static void MoveGroup\(int from, int to\)\s*\{(.*?)\r?\n\}').Groups[1].Value
if ($mgBody -notmatch 'g_scrollMemo\[from\]' -or $mgBody -notmatch 'g_scrollMemo\[to\] = memo') {
    $fail += 'MoveGroup 只搬了 g_groups 没搬 g_scrollMemo（拖动排序后两组互换滚动位置）'
}
# 45 悬停托管两样东西：标题栏文字（g_hoverText）与悬停卡片。它们讲的是“当前考察
#    的下标里现在是谁”，所以视图一变（滚动/缩放/尺寸/删组）两样就得一起重算。
#    曾有多处只刷了卡片：滚轮滚走内容后，标题一直停在旧条目名上，回车启动的是新
#    条目。收敛到 RefreshHoverView（内部 UpdateHoverText + RefreshCard），四处视图
#    变更点全部只许走它
$rhvBody = [regex]::Match($src, '(?s)static void RefreshHoverView\(void\)\s*\{(.*?)\r?\n\}').Groups[1].Value
if ($rhvBody -notmatch 'UpdateHoverText\(\)' -or $rhvBody -notmatch 'RefreshCard\(\)') {
    $fail += 'RefreshHoverView 没有同时重算悬停文字与卡片（两样必须一起刷）'
}
$viewSites = @{
    'ApplyCellBase' = '(?s)static void ApplyCellBase\(int v\)\s*\{(.*?)\r?\n\}'
    'DeleteGroup'   = '(?s)static void DeleteGroup\(int i\)\s*\{(.*?)\r?\n\}'
    'TIMER_SCROLL'  = '(?s)\} else if \(w == TIMER_SCROLL\) \{(.*?)\r?\n    \} else if'
    '回顶'           = '(?s)if \(g_scroll \|\| g_scrollTo\) \{(.*?)\r?\n            \}'
    'OnLButtonUp'   = '(?s)static BOOL OnLButtonUp\(void\)\s*\{(.*?)\r?\n\}'
    'DropFinish'    = '(?s)static void DropFinish\(HWND h, const DropCtx \*c\)\s*\{(.*?)\r?\n\}'
}
foreach ($k in $viewSites.Keys) {
    $body = [regex]::Match($src, $viewSites[$k]).Groups[1].Value
    if ($body -notmatch 'RefreshHoverView\(\)') {
        $fail += "$k 视图变了却没走 RefreshHoverView（悬停文字停在旧条目名上）"
    }
}
# 45 的另一半：数据变更（增/删/换/互换）走 SyncAndSave——它体内就是这两样加落盘。
# 只 SaveConfig 就等于只存盘不收尾：删掉的可能正是悬停格，屏幕上还画着死条目、
# 标题写着它的名字，而回车启动的是顺移上来的下一个
$ssBody = [regex]::Match($src, '(?s)static void SyncAndSave\(void\)\s*\{(.*?)\r?\n\}').Groups[1].Value
if ($ssBody -notmatch 'UpdateHoverText\(\)' -or $ssBody -notmatch 'RefreshCard\(\)') {
    $fail += 'SyncAndSave 没有同时重算悬停文字与卡片（数据变更的统一收尾缺一半）'
}
$sweepBody = [regex]::Match($src, '(?s)static void SweepCmd\(void\)\s*\{(.*?)\r?\n\}').Groups[1].Value
if ($sweepBody -match 'PruneInvalidItems\(\)' -and $sweepBody -notmatch 'SyncAndSave\(\)') {
    $fail += 'SweepCmd 清了失效项却不收尾（屏幕留着死条目、悬停文字写着它）'
}
# 46 撤销栈是整份状态的快照，不是操作日志：某个入口改了状态却没压栈，Ctrl+Z 并不会
#    “跳过”它——弹出来的快照来自更早的一次操作，于是一次撤销回到两件事之前（用户看到
#    的是“撤销把上一个也撤了”），Ctrl+Y 同理。条目/分组的入口逐个点名：漏压栈 = 一次
#    数据改动没有退路，不是少个便利功能。视图变更（滚动/缩放/主题/贴边）不在此表：
#    它们不在快照里，压了反而多出一层空撤销
$undoSites = @{
    'InsertSlotAt'       = '(?s)static void InsertSlotAt\(int vi\)\s*\{(.*?)\r?\n\}'
    'ClearSlotAt'        = '(?s)static void ClearSlotAt\(int vi\)\s*\{(.*?)\r?\n\}'
    'DeleteSlotAt'       = '(?s)static void DeleteSlotAt\(int vi\)\s*\{(.*?)\r?\n\}'
    'PruneInvalidItems'  = '(?s)static BOOL PruneInvalidItems\(void\)\s*\{(.*?)\r?\n\}'
    'PasteItemAt'        = '(?s)static void PasteItemAt\(int ii, const ClipItem \*ci\)\s*\{(.*?)\r?\n\}'
    'MoveGroup'          = '(?s)static void MoveGroup\(int from, int to\)\s*\{(.*?)\r?\n\}'
    'NewGroup'           = '(?s)static void NewGroup\(void\)\s*\{(.*?)\r?\n\}'
    'DeleteGroup'        = '(?s)static void DeleteGroup\(int i\)\s*\{(.*?)\r?\n\}'
    'HandleDroppedFiles' = '(?s)static int HandleDroppedFiles\(HWND h, HDROP hd, POINT p, UINT nf\)\s*\{(.*?)\r?\n\}'
    'ShowCellMenu'       = '(?s)static void ShowCellMenu\(int vi\)\s*\{(.*?)\r?\n\}'
    'ShowGroupMenu'      = '(?s)static void ShowGroupMenu\(int gi\)\s*\{(.*?)\r?\n\}'
    'OnLButtonUp'        = '(?s)static BOOL OnLButtonUp\(void\)\s*\{(.*?)\r?\n\}'
}
foreach ($k in $undoSites.Keys) {
    $body = [regex]::Match($src, $undoSites[$k]).Groups[1].Value
    # 落位核心在 DropApply 里按条懒压栈（整批一条都不收就不占撤销层），所以调 DropApply
    # 也算——但它自己必须真的压，否则这里就成了空转（下面是它的一句对账）
    if ($body -notmatch 'UndoPush\(\)' -and $body -notmatch 'DropApply\(') {
        $fail += "$k 改了快照里的状态却没压撤销栈（Ctrl+Z 会越过它去撤上一次）"
    }
}
$dropApplyBody = [regex]::Match($src, '(?s)static BOOL DropApply\(DropCtx \*c(.*?)\r?\n\}').Groups[1].Value
if ($dropApplyBody -notmatch 'UndoPush\(\)') {
    $fail += 'DropApply 落位前没压撤销栈（Ctrl+Z 会越过整批拖放去撤上一次）'
}
# 46 的另一半：分组名只有一个写入口（GroupSetName），空名晃成「未命名」就在那一道。
#    写两处就等着两边各滞一套兜底（重命名把页签清空过一次）；快照恢复的 memcpy
#    是唯一例外：它恢复的是曾经合法的名字，不该再被“修正”
$gnWrites = [regex]::Matches($src, 'wcpy\(g_groups\[[^\]]*\]\.name')
if ($gnWrites.Count -ne 1 -or $gsnBody -notmatch 'wcpy\(g_groups\[gi\]\.name') {
    $fail += "分组名有 $($gnWrites.Count) 处手写(wcpy g_groups[].name)，应只走 GroupSetName"
}
# 47 两个滚动区（格子区 g_scroll/g_scrollTo、侧栏 g_grpScroll）是同一条规则：内容或
#    可视高变了，偏移就得钳回范围。OnSize 两个都钳，删组却只钳了格子区——16 个分组
#    滚到底、删到只剩两组，侧栏每行都画在窗口上方（看着像分组全没了），点空白还会命中
#    原先看不见的那一行。写 g_grpScroll 的地方逐个点名：白名单外的写入点直接报出来，
#    新路径得自己记得钳
$dgBody = [regex]::Match($src, '(?s)static void DeleteGroup\(int i\)\s*\{(.*?)\r?\n\}').Groups[1].Value
if ($dgBody -notmatch 'ClampGrpScroll\(\)') {
    $fail += 'DeleteGroup 没钳侧栏滚动（删组后侧栏停在越界位：列表画到窗上方、点空白命中隐藏组）'
}
# 47（OnSize 这一段以前写成 '(?s)static void OnSize...*?ClampScroll();\s*\n\s*ClampGrpScroll();'——
#    `.*?` 没有封在函数体内，于是它会一直往后猬，猬到后面另一个函数的同名成对调用上。
#    R77 给 OnDpiChanged 加了同一对之后，这条就变成了「删掉 OnSize 的收钳也还是绿的」。
#    现在按函数体取，和 53 同一个形状。)
$osBody = [regex]::Match($src, '(?s)static void OnSize\(HWND h, LPARAM l\)\r?\n\{(.*?)\r?\n\}').Groups[1].Value
if ($osBody -notmatch 'ClampScroll\(\);\s*\r?\n\s*ClampGrpScroll\(\);') {
    $fail += 'OnSize 不再同时钳两个滚动区（窗口一变高，侧栏就停在越界位）'
}
$grpScrOk = @(
    'if (g_grpScroll > maxS) g_grpScroll = maxS;',
    'if (g_grpScroll < 0) g_grpScroll = 0;',
    'if (top - g_grpScroll < 0) g_grpScroll = top;',
    'else if (bottom - g_grpScroll > view) g_grpScroll = bottom - view;',
    'if (g_dragAutoSide) { g_grpScroll += g_dragAutoDir * g_grpH; ClampGrpScroll(); }',
    'g_grpScroll += d > 0 ? -g_grpH : g_grpH;'
)
$grpScrWrites = [regex]::Matches($src, '(?m)^.*g_grpScroll\s*(?:\+=|-=|(?<![=!<>])=(?!=)).*$') |
                 ForEach-Object { $_.Value.Trim() } |
                 Where-Object { $_ -notmatch '^static\b' }    # 声明行不是写入点
$unkGrp = @($grpScrWrites | Where-Object { $grpScrOk -notcontains $_ })
if ($unkGrp.Count) {
    $fail += ('g_grpScroll 出现新的写入点（自己钳了吗？）：' + ($unkGrp -join ' | '))
}
if ($grpScrWrites.Count -lt 6) {
    $fail += "g_grpScroll 写入点只剩 $($grpScrWrites.Count) 处（钳制 4 行 + 滚轮 + 自动滚）——有路径被删了"
}

# 48 条目换组只有一个写入口 ItemSetGroup：它顺手作废视图缓存。视图是按组过滤出来的
#    表（g_view），先改 group 再读 ViewCount/ItemAtView 就拿到旧成员表；而 SelectGroup
#    在「拖进的正是当前组」时早退（不换组就不收尾），那条路兜不住。过滤视图下把别组
#    的条目拖到当前组行上刚好走到它：条目归属变了、屏幕还是旧排布。AddItemRaw /
#    UndoRestore 里的 `it->group =` 不算：它们给刚分配/刚恢复的槽赋值，各自随后
#    ViewDirty
$igWrites = [regex]::Matches($src, 'g_items\[[^\]]+\]\.group\s*=[^=]')
if ($igWrites.Count -ne 1) {
    $fail += "条目换组有 $($igWrites.Count) 处裸写，应只走 ItemSetGroup（它顺手作废视图缓存）"
}
$isgBody = [regex]::Match($src, '(?s)static void ItemSetGroup\(int ii, int group\)\s*\{(.*?)\r?\n\}').Groups[1].Value
if ($isgBody -notmatch 'ViewDirty\(\)') {
    $fail += 'ItemSetGroup 改了归属却没作废视图缓存（视图停在旧成员表上）'
}

# 49 模态框的键盘闭环靠 IsDialogMessage：Tab 换焦点、回车点默认按钮、Esc 发
#    IDCANCEL，全在它肚子里。没了它，模态框就只剩鼠标（用户拿不到“取消”的退路）。
#    热键捕获框是例外（tabNav=FALSE）：它自己吃 WM_KEYDOWN，所以 Esc 必须自己处理。
#    这两处都不是我们自己写的逻辑，一旦被“简化”掉，回车/Esc 就静默失效——
#    画面门禁第 4 条从真实对话框上验这一条（tests/pixels.ps1）
$rmBody = [regex]::Match($src, '(?s)static HWND RunModal\((.*?)\r?\n\}').Groups[1].Value
if ($rmBody -notmatch 'if \(!tabNav \|\| !IsDialogMessageW\(dlg, &msg\)\)') {
    $fail += 'RunModal 没把 IsDialogMessage 接上（模态框的 Tab/回车/Esc 全没了）'
}
$capBody = [regex]::Match($src, '(?s)static LRESULT CALLBACK CapProc\((.*?)\r?\n\}').Groups[1].Value
if ($capBody -notmatch 'vk == VK_ESCAPE') {
    $fail += '热键捕获框没有 Esc 分支（按 Esc 出不去，只剩标题栏 X）'
}

# 50 对话框的编辑框必须按字段容量设上限：不设就是 Win32 默认的 32767，而字段只有
#    47/191/95/259 字。用户在框里打了 200 字参数、按确定，GetWindowTextW 静默截到 191——
#    屏幕上看到一个值，存下去是另一个（命令行可能被截在引号中间，跑起来就错）。
#    上限只有 OnDlgCreate 的建框循环一处，所以全文件计数必须恰好 1，且必须按 cch 算
$limWrites = [regex]::Matches($src, 'EM_SETLIMITTEXT')
if ($limWrites.Count -ne 1) {
    $fail += "编辑框容量上限有 $($limWrites.Count) 处（应为 1，且在建框循环里）——有字段会静默截断输入"
}
if ($src -notmatch 'EM_SETLIMITTEXT, \(WPARAM\)\(c->f\[i\]\.cch - 1\)') {
    $fail += '编辑框容量上限不是按字段容量算的（写死数字会和字段容量走偏）'
}

# 51 只有原子保存成功才能清除脏位。写入、刷盘和替换失败都归同一条重试路径。
$saveBody = [regex]::Match($src, '(?s)static void SaveConfig\(void\)\r?\n\{(.*?)\r?\n\}').Groups[1].Value
if ($saveBody -notmatch 'if \(!TrySaveConfig\(\)\)\s*\{\s*CfgSaveFailed\(\);\s*return;\s*\}') {
    $fail += 'SaveConfig 保存失败没有走 CfgSaveFailed'
}
if ([regex]::Matches($src, '(?m)^\s*(?!static\b)[^/\r\n]*\bg_cfgDirty\s*=\s*FALSE;').Count -ne 1 -or
    $saveBody -notmatch 'g_cfgDirty = FALSE') {
    $fail += '仅 SaveConfig 成功后可以清除脏位'
}
$csfBody = [regex]::Match($src, '(?s)static void CfgSaveFailed\(void\)\r?\n\{(.*?)\r?\n\}').Groups[1].Value
if ($csfBody -notmatch 'g_cfgDirty = TRUE' -or $csfBody -notmatch 'Notify\(') {
    $fail += 'CfgSaveFailed 没有同时做到「置脏重试」与「告诉用户」'
}

# 52 容量到顶必须出声：插入格子/粘贴新格/新建分组三条路到顶时都是「按了没反应」，
#    用户分不清是满了还是坏了。粘贴那条还无条件回一句「已粘贴」——满格时给没发生的
#    事盖章（与 R35 的空剪贴板、假的 COPY 回执同一个毛病）。所以三处都要有解释，
#    且回执必须看返回值。装载路径不在此列：它装不下时另有 .bak 兜底
$insBody = [regex]::Match($src, '(?s)static void InsertSlotAt\(int vi\)\r?\n\{(.*?)\r?\n\}').Groups[1].Value
if ($insBody -notmatch 'NotifyItemsFull\(\)') {
    $fail += 'InsertSlotAt 到顶时静默返回（「在此插入格子」没反应也不说为什么）'
}
$pinBody = [regex]::Match($src, '(?s)static BOOL PasteItemNew\(const ClipItem \*ci\)\r?\n\{(.*?)\r?\n\}').Groups[1].Value
if ($pinBody -notmatch 'NotifyItemsFull\(\)' -or $pinBody -notmatch 'return FALSE') {
    $fail += 'PasteItemNew 没把「满格」告诉调用方（会报粘贴成功而实际什么也没发生）'
}
if ($src -notmatch 'if \(ok\) NotifyFmt\(L"已粘贴') {
    $fail += 'Ctrl+V 的回执不再看返回值（回到了无条件「已粘贴」）'
}
$ngBody = [regex]::Match($src, '(?s)static void NewGroup\(void\)\r?\n\{(.*?)\r?\n\}').Groups[1].Value
if ($ngBody -notmatch 'NotifyFmt\(') {
    $fail += 'NewGroup 到顶时静默返回（新建分组没反应也不说为什么）'
}

# 53 DPI 切换这一条路此前一个字都没被门禁提过，而它要在一条消息里换掉四套东西：
#    度量、字体画刷、栅格几何、图标尺寸。少换一套的症状都是「挪到另一个显示器后只有
#    一半跟着变」。而它在这台机器上**测不了**：只有一块 96dpi 显示器，且
#    WM_DPICHANGED 的 lParam 是进程内 RECT 指针，跨进程塞不进去（塞了就是野指针）。
#    所以这里是形状门禁：五个动作一个都不允许少。
$dpiBody = [regex]::Match($src, '(?s)static void OnDpiChanged\(HWND h, WPARAM w, LPARAM l\)\r?\n\{(.*?)\r?\n\}').Groups[1].Value
if ($dpiBody -notmatch 'ScaleMetrics\(\);') { $fail += 'OnDpiChanged 不重算度量（标题栏/格宽/侧栏行高停在旧 DPI 上）' }
if ($dpiBody -notmatch 'MakeFontsAndBrushes\(\);') { $fail += 'OnDpiChanged 不重建字体画刷（字号与边框停在旧 DPI 上）' }
if ($dpiBody -notmatch 'UpdateCell\(\);') { $fail += 'OnDpiChanged 不重算栅格（列数/格宽用旧间距）' }
if ($dpiBody -notmatch 'DropAllIcons\(\);') { $fail += 'OnDpiChanged 不丢图标缓存（图标被拉伸发虚）' }
if ($dpiBody -notmatch 'ClampScroll\(\);\s*\r?\n\s*ClampGrpScroll\(\);') {
    $fail += 'OnDpiChanged 不收钳滚动位（像素尺寸不变的 DPI 切换不走 OnSize，会滚过尾部）'
}

# 54 滚动位是“行高中子 + 内容长度”的派生量。两处写点漏了重算：
#    a) UpdateCell() 换栅格（改单元格大小 / 改窗宽 / 换 DPI）时行高变了，滚位停在
#       旧行高的中间：顶行被切一半，鼠标一路往下都是错位的一行，直到盲滚一格才对齐。
#       seqtest 随机序列 12001 步里就挂着这个错位（它不看画面，但滚位与行高不同余是纯算术）。
#    b) ItemSetGroup() 把条目挪出当前组（删组重编号 / 拖去别组）后视图变短，滚动上限
#       跟着变小，而旧滚位没人收：整屏空白，要自己滚回去才看得见东西。
#    这两条是同一个规矩的两次露头：换内容或换几何 → 重算派生。
$ucBody = [regex]::Match($src, '(?s)static void UpdateCell\(void\)\r?\n\{(.*?)\r?\n\}').Groups[1].Value
if ($ucBody -notmatch 'g_scroll = g_scroll / RowPitch\(\) \* RowPitch\(\);|AlignScrolls\(\);') {
    $fail += 'UpdateCell 不对齐滚动位（换行高后顶行被切一半，鼠标一路错位一行）'
}
$isgBody = [regex]::Match($src, '(?s)static void ItemSetGroup\(int ii, int group\)\r?\n\{(.*?)\r?\n\}').Groups[1].Value
if ($isgBody -notmatch 'ViewDirty\(\);\s*\r?\n(?:\s*//.*\r?\n)*\s*ClampScroll\(\);') {
    $fail += 'ItemSetGroup 不收钳滚动位（条目被挪走后整屏空白）'
}

# 55 门禁不许抢占用户的桌面。之前的画面门禁会 SetCursorPos 把鼠标拽走、用 IDM_TRAY_SHOW
#    抢前台：测的东西是对的，代价是人还在打字就跳出一个大窗口、鼠标自己跑掉。
#    规矩在 tests/uiquiet.ps1：真正调 SetCursorPos 的脚本必须同时等用户空闲。
#    这里只看 P/Invoke 声明（`extern bool SetCursorPos`），不看注释里提到的名字。
foreach ($f in Get-ChildItem (Join-Path $PSScriptRoot '..\tests') -Filter *.ps1 -ErrorAction SilentlyContinue) {
    $t = [IO.File]::ReadAllText($f.FullName)
    if ($t -match 'extern\s+bool\s+SetCursorPos\s*\(' -and $t -notmatch 'Wait-UserIdle') {
        $fail += "$($f.Name) 会移动物理鼠标却不等用户空闲（抢正在用电脑的人）"
    }
}

# 61 移动物理鼠标这件事只许有一个落点。55 要求“调 SetCursorPos 就得等用户空闲”，
#    但等空闲只是把打扰挪到人没在打字的时候——人看着屏幕时鼠标自己跑掉，一样是抢电脑。
#    现在只剩一处真需要：pixels 的自动移出收起（HIDE_DELAY_MS=30+心跳 120ms）要判
#    “面板真被人占着”，这只有真光标在框内才能证；其余脚本一律不许碰光标。
#    写法：只看调用（`::SetCursorPos(`），注释里提到名字不算。
foreach ($f in Get-ChildItem (Join-Path $PSScriptRoot '..\tests') -Filter *.ps1 -ErrorAction SilentlyContinue) {
    if ($f.Name -eq 'pixels.ps1') { continue }
    if ([IO.File]::ReadAllText($f.FullName) -match '::SetCursorPos\s*\(') {
        $fail += "$($f.Name) 在移动物理鼠标（只允许 pixels.ps1 一处，见 uiquiet 规矩 3）"
    }
}

# 57 滚位只有一套对齐口径。RowPitch()=g_cell+g_gap，而 g_cell 是由列数反推的——
#    每拉一下窗宽行距就变，于是“行距的整数倍”这个口径会同时过期在三份副本上：
#    当前值、缓动目标、切组备忘（撤销快照里存的也是备忘）。R78 只对齐了当前值，
#    结果是“拉宽→切组”把旧行距的值恢复回来，首行被切一半且永久错位。
#    所以口径只能有一个实现（AlignScrolls），两个入口都必须走它，它自己必须覆盖三份。
$asBody = [regex]::Match($src, '(?s)static void AlignScrolls\(void\)\r?\n\{(.*?)\r?\n\}').Groups[1].Value
if ($asBody -notmatch 'g_scrollMemo\[') {
    $fail += 'AlignScrolls 没对齐切组备忘（拉宽后切组/撤销会把旧行距的滚位恢复回来）'
}
if ($asBody -notmatch 'g_scrollTo') {
    $fail += 'AlignScrolls 没对齐缓动目标（缓动结束会停在半行）'
}
$ucBody = [regex]::Match($src, '(?s)static void UpdateCell\(void\)\r?\n\{(.*?)\r?\n\}').Groups[1].Value
if ($ucBody -notmatch 'AlignScrolls\(\);') {
    $fail += 'UpdateCell 没走 AlignScrolls（行距变了只对当前滚位不碰备忘）'
}
$urBody = [regex]::Match($src, '(?s)static void SnapLoad\(const BYTE \*r\)\r?\n\{(.*?)\r?\n\}').Groups[1].Value
if ($urBody -notmatch 'AlignScrolls\(\);\s*\r?\n\s*ClampScroll\(\);') {
    $fail += 'SnapLoad 没在恢复备忘前对齐行距（撤销一次就栽回半行滚位）'
}

# 67 探针不许自带产品副本。libtest/rdlinetest/nametest 曾经各自抄了一份 wcpy/RdLine/NameFromPath
#    来测——于是产品改了、探针照样绿（R104 真在 RdLine 里找到一处：超长行整行变成空字符串）。
#    规矩：没有 include 产品文件的探针，不得定义与产品同名的 static 函数。
$prodNames = [regex]::Matches($src, '(?m)^static [A-Za-z_][\w \*]*?\b([A-Za-z_]\w*)\s*\(') |
    ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique
foreach ($tf in Get-ChildItem (Join-Path $root 'tests\*.c')) {
    $tt = [IO.File]::ReadAllText($tf.FullName)
    if ($tt -match '#include\s+"\.\./claunch\.c"') { continue }
    $own = [regex]::Matches($tt, '(?m)^static [A-Za-z_][\w \*]*?\b([A-Za-z_]\w*)\s*\(') |
        ForEach-Object { $_.Groups[1].Value }
    $dup = @($own | Where-Object { $prodNames -contains $_ })
    if ($dup.Count -gt 0) {
        $fail += "$($tf.Name) 没 include 产品却自带产品实现（测的是副本）：$($dup -join ', ')"
    }
}

# 68 入库的 .ps1 必须带 UTF-8 BOM：Windows 自带的 powershell.exe（5.1）按 ANSI 读无 BOM
# 的文件，中文注释解码成乱码，连行尾都能被吃掉——README 写的 `pwsh -File build.ps1` 换成
# `powershell -File build.ps1` 就是语法错（实测 Unexpected token 'ml64'），全仓 17 个脚本一起哑。
# 纯 ASCII 的文件免检（不需要 BOM 也不含歧义字节）；tmp/ 是本地草稿，不入库
$noBom = @()
foreach ($f in (Get-ChildItem -Path $root -Recurse -File -Filter *.ps1 |
                Where-Object { $_.FullName -notmatch '\\(?:\.git|tmp)\\' })) {
    $bytes = [System.IO.File]::ReadAllBytes($f.FullName)
    $ascii = $true
    foreach ($x in $bytes) { if ($x -gt 0x7F) { $ascii = $false; break } }
    if ($ascii) { continue }
    if ($bytes.Count -lt 3 -or $bytes[0] -ne 0xEF -or $bytes[1] -ne 0xBB -or $bytes[2] -ne 0xBF) {
        $noBom += $f.Name
    }
}
if ($noBom.Count -gt 0) {
    $fail += "68. 无 BOM 的 .ps1（powershell.exe 5.1 会按 ANSI 解码成语法错）：$($noBom -join ', ')"
}

# 69 门禁必须跑静态分析器。/analyze 头一次跑就抓到一条真隐患（见 BACKLOG R111），
# 而它在此前十二年里没人抳过。写在这里是因为“分析器已接进门禁”是个形状断言：
# 有人把 -Analyze 从 gate.ps1 里删掉，门禁不会红，只有这个检查会。
$gateSrc = Get-Content (Join-Path $root 'tests/gate.ps1') -Raw
$buildSrc = Get-Content (Join-Path $root 'build.ps1') -Raw
$gateAnalyze = $gateSrc -match "n\s*=\s*'build'[^\}]*-Analyze"
$buildHas = $buildSrc -match 'param\([^)]*\$Analyze'
if (!$gateAnalyze -or !$buildHas) {
    $fail += "69. 静态分析没接进门禁（gate 传 -Analyze=$gateAnalyze，build.ps1 收 -Analyze=$buildHas）——它只在 manually 跑的时候有用就不叫门禁"
}

# 70 构建、行为探针、二进制检查用同一套 MSVC。每个脚本仍可单独调用。
foreach ($entry in 'build.ps1', 'tests/run.ps1', 'docs/invariants.ps1') {
    $scriptText = Get-Content -LiteralPath $entry -Raw
    if ($scriptText -notmatch "(?m)^\s*& .*'tools/msvc\.ps1'" -or $scriptText -match 'vswhere[.]exe') {
        $fail += "70. $entry 没有统一使用 tools/msvc.ps1"
    }
}
if ($buildSrc -notmatch '\$LASTEXITCODE -ne 0' -or $buildSrc -notmatch 'Remove-Item -LiteralPath \$outputPath') {
    $fail += '70. 构建必须检查退出码并移除旧产物'
}

if ($fail) {    $fail | ForEach-Object { Write-Host "FAIL: $_" }
    throw 'architecture invariants violated'
}
Write-Host 'architecture invariants: all hold'


